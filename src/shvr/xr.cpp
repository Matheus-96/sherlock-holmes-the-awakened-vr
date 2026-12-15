// Sonda 4.1 (#20): rota D3D9 -> D3D9On12 -> D3D12 -> OpenXR (VDXR 32-bit). Adaptada do coc-vr.
// So o caminho mono: copia o backbuffer para um quad plano. Curva, gamma e taxa sao da #21.
#include "xr.h"
#include "log.h"

#include <d3d9on12.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace xr {
namespace {

int g_mode = 2, g_testColor = 0, g_recenterKey = VK_F10;
float g_quadW = 2.4f, g_quadDist = 2.0f;

ComPtr<ID3D12Device> g_dev;
ComPtr<ID3D12CommandQueue> g_queue;
ComPtr<ID3D12CommandAllocator> g_alloc;
ComPtr<ID3D12GraphicsCommandList> g_cl;
ComPtr<ID3D12Fence> g_fence;
HANDLE g_fenceEvent = nullptr;
UINT64 g_fenceValue = 0;

XrInstance g_inst = XR_NULL_HANDLE;
XrSystemId g_sys = 0;
XrSession g_sess = XR_NULL_HANDLE;
XrSpace g_local = XR_NULL_HANDLE, g_view = XR_NULL_HANDLE;
PFN_xrGetDisplayRefreshRateFB g_getRate = nullptr;

HANDLE g_thread = nullptr;
std::atomic<bool> g_quit{false}, g_sessRunning{false};

// swapchain do quad: criado e preenchido pela thread do jogo, lido pela thread XR (g_lock)
CRITICAL_SECTION g_lock;
XrSwapchain g_chain = XR_NULL_HANDLE;
std::vector<XrSwapchainImageD3D12KHR> g_images;
uint32_t g_chainW = 0, g_chainH = 0;
bool g_imageReady = false;

// por device D3D9 (o jogo cria o device duas vezes): so a thread do jogo mexe
IDirect3DDevice9* g_owner = nullptr;
IDirect3DDevice9On12* g_on12 = nullptr;
IDirect3DTexture9* g_stage = nullptr;
IDirect3DSurface9* g_stageSurf = nullptr;
bool g_failed = false;

bool Ok(XrResult r, const char* what) {
    if (XR_SUCCEEDED(r)) return true;
    char s[XR_MAX_RESULT_STRING_SIZE] = "?";
    if (g_inst) xrResultToString(g_inst, r, s);
    Log("xr: FALHA %s -> %s (%d)", what, s, static_cast<int>(r));
    return false;
}

bool Fail(const char* what, HRESULT hr) {
    Log("xr: FALHA %s -> 0x%08lx; ponte desligada", what, hr);
    g_failed = true;
    return false;
}

// ---------------------------------------------------------------- D3D12
bool InitD3D12(const LUID* luid, D3D_FEATURE_LEVEL level) {
    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter1> adapter;
    HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr))
        hr = luid ? factory->EnumAdapterByLuid(*luid, IID_PPV_ARGS(&adapter))
                  : factory->EnumAdapters1(0, &adapter);
    if (FAILED(hr)) return Fail("adaptador DXGI", hr);
    DXGI_ADAPTER_DESC1 desc;
    adapter->GetDesc1(&desc);
    hr = D3D12CreateDevice(adapter.Get(), level, IID_PPV_ARGS(&g_dev));
    if (FAILED(hr)) return Fail("D3D12CreateDevice", hr);
    D3D12_COMMAND_QUEUE_DESC qd{};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (FAILED(hr = g_dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&g_queue))) ||
        FAILED(hr = g_dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&g_alloc))) ||
        FAILED(hr = g_dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_alloc.Get(), nullptr,
                                             IID_PPV_ARGS(&g_cl))) ||
        FAILED(hr = g_dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence))))
        return Fail("fila/lista/fence D3D12", hr);
    g_cl->Close();
    g_fenceEvent = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    Log("xr: D3D12 no adaptador \"%ls\", FL minimo 0x%x", desc.Description, static_cast<unsigned>(level));
    return true;
}

// ---------------------------------------------------------------- thread OpenXR
void PollEvents(bool* exited) {
    XrEventDataBuffer ev{XR_TYPE_EVENT_DATA_BUFFER};
    while (xrPollEvent(g_inst, &ev) == XR_SUCCESS) {
        if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            auto* s = reinterpret_cast<XrEventDataSessionStateChanged*>(&ev);
            Log("xr: estado da sessao %d", static_cast<int>(s->state));
            if (s->state == XR_SESSION_STATE_READY) {
                XrSessionBeginInfo b{XR_TYPE_SESSION_BEGIN_INFO};
                b.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                if (Ok(xrBeginSession(g_sess, &b), "xrBeginSession")) {
                    g_sessRunning = true;
                    float hz = 0;
                    if (g_getRate && XR_SUCCEEDED(g_getRate(g_sess, &hz)))
                        Log("xr: taxa do headset %.0f Hz", hz);
                }
            } else if (s->state == XR_SESSION_STATE_STOPPING) {
                g_sessRunning = false;
                Ok(xrEndSession(g_sess), "xrEndSession");
            } else if (s->state == XR_SESSION_STATE_EXITING ||
                       s->state == XR_SESSION_STATE_LOSS_PENDING) {
                g_sessRunning = false;
                *exited = true;
            }
        }
        ev = {XR_TYPE_EVENT_DATA_BUFFER};
    }
}

// Quad vertical a g_quadDist metros, na direcao (so yaw) em que a cabeca olha agora.
bool PlaceQuad(XrTime t, XrPosef* out) {
    XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
    if (XR_FAILED(xrLocateSpace(g_view, g_local, t, &loc))) return false;
    const XrSpaceLocationFlags need =
        XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    if ((loc.locationFlags & need) != need) return false;
    const XrQuaternionf q = loc.pose.orientation;
    float fx = -2 * (q.x * q.z + q.w * q.y), fz = -(1 - 2 * (q.x * q.x + q.y * q.y));  // R * -Z
    const float n = std::sqrt(fx * fx + fz * fz);
    if (n < 1e-4f) return false;
    fx /= n;
    fz /= n;
    const float yaw = std::atan2(-fx, -fz);
    out->orientation = {0, std::sin(yaw / 2), 0, std::cos(yaw / 2)};
    out->position = {loc.pose.position.x + fx * g_quadDist, loc.pose.position.y,
                     loc.pose.position.z + fz * g_quadDist};
    Log("xr: quad em (%.2f %.2f %.2f), yaw %.1f graus", out->position.x, out->position.y,
        out->position.z, yaw * 57.2958f);
    return true;
}

DWORD WINAPI XrThread(void*) {
    XrPosef pose{{0, 0, 0, 1}, {0, 0, -2}};
    bool placed = false, keyDown = false, exitAsked = false, exited = false;
    ULONGLONG quitAt = 0;
    XrTime last = 0;
    double sumMs = 0;
    long frames = 0, shown = 0;
    while (!exited) {
        PollEvents(&exited);
        if (g_quit) {
            if (!quitAt) quitAt = GetTickCount64();
            if (!g_sessRunning && !exitAsked) break;
            if (!exitAsked) {
                exitAsked = true;
                Ok(xrRequestExitSession(g_sess), "xrRequestExitSession");
            }
            if (GetTickCount64() - quitAt > 2000) {
                Log("xr: o runtime nao encerrou a sessao em 2 s");
                break;
            }
        }
        if (!g_sessRunning) {
            Sleep(10);
            continue;
        }
        XrFrameState fs{XR_TYPE_FRAME_STATE};
        if (!Ok(xrWaitFrame(g_sess, nullptr, &fs), "xrWaitFrame")) break;
        if (!Ok(xrBeginFrame(g_sess, nullptr), "xrBeginFrame")) break;
        if (last) sumMs += (fs.predictedDisplayTime - last) * 1e-6;
        last = fs.predictedDisplayTime;

        const bool key = (GetAsyncKeyState(g_recenterKey) & 0x8000) != 0;
        if (key && !keyDown) placed = false;
        keyDown = key;

        XrCompositionLayerQuad quad{XR_TYPE_COMPOSITION_LAYER_QUAD};
        const XrCompositionLayerBaseHeader* layers[1] = {
            reinterpret_cast<XrCompositionLayerBaseHeader*>(&quad)};
        XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
        end.displayTime = fs.predictedDisplayTime;
        end.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        end.layers = layers;
        EnterCriticalSection(&g_lock);
        if (fs.shouldRender && g_imageReady) {
            if (!placed) placed = PlaceQuad(fs.predictedDisplayTime, &pose);
            if (placed) {
                quad.space = g_local;
                quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
                quad.subImage.swapchain = g_chain;
                quad.subImage.imageRect = {{0, 0},
                                           {static_cast<int>(g_chainW), static_cast<int>(g_chainH)}};
                quad.pose = pose;
                quad.size = {g_quadW, g_quadW * g_chainH / g_chainW};
                end.layerCount = 1;
                ++shown;
            }
        }
        const bool sent = Ok(xrEndFrame(g_sess, &end), "xrEndFrame");
        LeaveCriticalSection(&g_lock);
        if (!sent) break;
        if (++frames == 600) {
            Log("xr: 600 quadros, %ld com imagem, periodo medio %.2f ms", shown, sumMs / frames);
            frames = shown = 0;
            sumMs = 0;
        }
    }
    g_sessRunning = false;
    Log("xr: thread OpenXR encerrada");
    return 0;
}

// ---------------------------------------------------------------- OpenXR
bool InitOpenXr() {
    uint32_t n = 0;
    if (!Ok(xrEnumerateInstanceExtensionProperties(nullptr, 0, &n, nullptr), "extensoes")) return false;
    std::vector<XrExtensionProperties> exts(n, {XR_TYPE_EXTENSION_PROPERTIES});
    xrEnumerateInstanceExtensionProperties(nullptr, n, &n, exts.data());
    bool d3d12 = false, rate = false;
    for (const auto& e : exts) {
        d3d12 |= !strcmp(e.extensionName, XR_KHR_D3D12_ENABLE_EXTENSION_NAME);
        rate |= !strcmp(e.extensionName, XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
    }
    if (!d3d12) {
        Log("xr: runtime sem XR_KHR_D3D12_enable");
        return false;
    }
    std::vector<const char*> enabled = {XR_KHR_D3D12_ENABLE_EXTENSION_NAME};
    if (rate) enabled.push_back(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
    XrInstanceCreateInfo ici{XR_TYPE_INSTANCE_CREATE_INFO};
    strcpy_s(ici.applicationInfo.applicationName, "shvr");
    ici.applicationInfo.apiVersion = XR_API_VERSION_1_0;
    ici.enabledExtensionCount = static_cast<uint32_t>(enabled.size());
    ici.enabledExtensionNames = enabled.data();
    if (!Ok(xrCreateInstance(&ici, &g_inst), "xrCreateInstance")) return false;
    XrInstanceProperties props{XR_TYPE_INSTANCE_PROPERTIES};
    xrGetInstanceProperties(g_inst, &props);
    Log("xr: runtime %s", props.runtimeName);
    XrSystemGetInfo sgi{XR_TYPE_SYSTEM_GET_INFO};
    sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    if (!Ok(xrGetSystem(g_inst, &sgi, &g_sys), "xrGetSystem (headset conectado?)")) return false;
    PFN_xrGetD3D12GraphicsRequirementsKHR getReq = nullptr;
    xrGetInstanceProcAddr(g_inst, "xrGetD3D12GraphicsRequirementsKHR",
                          reinterpret_cast<PFN_xrVoidFunction*>(&getReq));
    if (rate)
        xrGetInstanceProcAddr(g_inst, "xrGetDisplayRefreshRateFB",
                              reinterpret_cast<PFN_xrVoidFunction*>(&g_getRate));
    XrGraphicsRequirementsD3D12KHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D12_KHR};
    if (!getReq || !Ok(getReq(g_inst, g_sys, &req), "xrGetD3D12GraphicsRequirementsKHR")) return false;
    if (!InitD3D12(&req.adapterLuid, req.minFeatureLevel)) return false;

    XrGraphicsBindingD3D12KHR gb{XR_TYPE_GRAPHICS_BINDING_D3D12_KHR};
    gb.device = g_dev.Get();
    gb.queue = g_queue.Get();
    XrSessionCreateInfo sci{XR_TYPE_SESSION_CREATE_INFO};
    sci.next = &gb;
    sci.systemId = g_sys;
    if (!Ok(xrCreateSession(g_inst, &sci, &g_sess), "xrCreateSession")) return false;
    XrReferenceSpaceCreateInfo rs{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    rs.poseInReferenceSpace.orientation.w = 1;
    rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    if (!Ok(xrCreateReferenceSpace(g_sess, &rs, &g_local), "space LOCAL")) return false;
    rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    if (!Ok(xrCreateReferenceSpace(g_sess, &rs, &g_view), "space VIEW")) return false;
    g_thread = CreateThread(nullptr, 0, XrThread, nullptr, 0, nullptr);
    return g_thread != nullptr;
}

// Init uma vez, na primeira chamada de Direct3DCreate9 (fora do loader lock).
bool Ready() {
    static int state = 0;  // 0 = nao tentou, 1 = ok, -1 = falhou
    if (!state) {
        state = -1;
        if (g_mode == 1 && InitD3D12(nullptr, D3D_FEATURE_LEVEL_11_0)) state = 1;
        if (g_mode == 2) {
            if (InitOpenXr())
                state = 1;
            else
                Shutdown();
        }
    }
    return state == 1;
}

// ---------------------------------------------------------------- copia
bool EnsureSwapchain(const D3D12_RESOURCE_DESC& d) {
    const uint32_t w = static_cast<uint32_t>(d.Width), h = d.Height;
    if (g_chain && g_chainW == w && g_chainH == h) return true;
    if (g_chain) {
        EnterCriticalSection(&g_lock);
        g_imageReady = false;
        xrDestroySwapchain(g_chain);
        g_chain = XR_NULL_HANDLE;
        LeaveCriticalSection(&g_lock);
    }
    uint32_t n = 0;
    xrEnumerateSwapchainFormats(g_sess, 0, &n, nullptr);
    std::vector<int64_t> formats(n);
    xrEnumerateSwapchainFormats(g_sess, n, &n, formats.data());
    char list[256] = "";
    for (int64_t f : formats) {
        const size_t len = strlen(list);
        snprintf(list + len, sizeof(list) - len, " %lld", f);
    }
    Log("xr: formatos de swapchain do runtime:%s", list);
    // A copia exige o mesmo grupo typeless da textura de estagio (B8G8R8A8).
    int64_t format = 0;
    for (int64_t want : {DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, DXGI_FORMAT_B8G8R8A8_UNORM}) {
        for (int64_t f : formats)
            if (f == want) format = want;
        if (format) break;
    }
    if (!format) return Fail("formato de swapchain B8G8R8A8", E_FAIL);
    XrSwapchainCreateInfo ci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
    ci.format = format;
    ci.sampleCount = ci.faceCount = ci.arraySize = ci.mipCount = 1;
    ci.width = w;
    ci.height = h;
    XrSwapchain chain = XR_NULL_HANDLE;
    if (!Ok(xrCreateSwapchain(g_sess, &ci, &chain), "xrCreateSwapchain")) return Fail("swapchain", E_FAIL);
    xrEnumerateSwapchainImages(chain, 0, &n, nullptr);
    g_images.assign(n, {XR_TYPE_SWAPCHAIN_IMAGE_D3D12_KHR});
    xrEnumerateSwapchainImages(chain, n, &n,
                               reinterpret_cast<XrSwapchainImageBaseHeader*>(g_images.data()));
    EnterCriticalSection(&g_lock);
    g_chain = chain;
    g_chainW = w;
    g_chainH = h;
    LeaveCriticalSection(&g_lock);
    Log("xr: swapchain %ux%u formato %lld, %u imagens", w, h, format, n);
    return true;
}

bool WaitFence() {
    if (g_fence->GetCompletedValue() >= g_fenceValue) return true;
    g_fence->SetEventOnCompletion(g_fenceValue, g_fenceEvent);
    return WaitForSingleObject(g_fenceEvent, 2000) == WAIT_OBJECT_0;
}

// Copia o recurso desembrulhado para uma imagem do swapchain, na fila D3D12.
bool CopyToSwapchain(ID3D12Resource* src) {
    uint32_t index = 0;
    XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = 100 * 1000000LL;
    if (!Ok(xrAcquireSwapchainImage(g_chain, &ai, &index), "xrAcquireSwapchainImage") ||
        xrWaitSwapchainImage(g_chain, &wi) != XR_SUCCESS || !WaitFence())
        return Fail("imagem do swapchain", E_FAIL);
    g_alloc->Reset();
    g_cl->Reset(g_alloc.Get(), nullptr);
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = g_images[index].texture;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
    g_cl->ResourceBarrier(1, &b);
    g_cl->CopyResource(g_images[index].texture, src);  // src em COMMON: promocao implicita
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    g_cl->ResourceBarrier(1, &b);
    HRESULT hr = g_cl->Close();
    if (FAILED(hr)) return Fail("lista de copia", hr);
    ID3D12CommandList* lists[] = {g_cl.Get()};
    g_queue->ExecuteCommandLists(1, lists);
    XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    return Ok(xrReleaseSwapchainImage(g_chain, &ri), "xrReleaseSwapchainImage");
}

bool BindDevice(IDirect3DDevice9* dev) {
    ReleaseDevice();
    g_owner = dev;
    HRESULT hr = dev->QueryInterface(__uuidof(IDirect3DDevice9On12), reinterpret_cast<void**>(&g_on12));
    Log("xr: device %p QueryInterface(IDirect3DDevice9On12) -> 0x%08lx", dev, hr);
    if (FAILED(hr)) return Fail("device sem D3D9On12", hr);
    return true;
}

bool EnsureStage(const D3DSURFACE_DESC& back) {
    if (g_stage) return true;
    // O backbuffer e X8R8G8B8; o estagio e A8R8G8B8 para casar com o swapchain B8G8R8A8.
    HRESULT hr = g_owner->CreateTexture(back.Width, back.Height, 1, D3DUSAGE_RENDERTARGET,
                                        D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &g_stage, nullptr);
    if (FAILED(hr)) return Fail("textura de estagio", hr);
    g_stage->GetSurfaceLevel(0, &g_stageSurf);
    Log("xr: estagio %ux%u (backbuffer fmt=%d msaa=%d)", back.Width, back.Height, back.Format,
        back.MultiSampleType);
    return true;
}

// backbuffer -> estagio -> desembrulha -> (swapchain) -> devolve ao D3D9On12
void Deliver() {
    IDirect3DSurface9* back = nullptr;
    HRESULT hr = g_owner->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back);
    if (FAILED(hr)) {
        Fail("GetBackBuffer", hr);
        return;
    }
    D3DSURFACE_DESC desc;
    back->GetDesc(&desc);
    if (!EnsureStage(desc)) {
        back->Release();
        return;
    }
    hr = g_testColor ? g_owner->ColorFill(g_stageSurf, nullptr, D3DCOLOR_XRGB(230, 120, 0))
                     : g_owner->StretchRect(back, nullptr, g_stageSurf, nullptr, D3DTEXF_NONE);
    back->Release();
    if (FAILED(hr)) {
        Fail(g_testColor ? "ColorFill" : "StretchRect", hr);
        return;
    }
    ComPtr<ID3D12Resource> res;
    hr = g_on12->UnwrapUnderlyingResource(g_stage, g_queue.Get(), IID_PPV_ARGS(&res));
    if (FAILED(hr)) {
        Fail("UnwrapUnderlyingResource", hr);
        return;
    }
    const D3D12_RESOURCE_DESC rd = res->GetDesc();
    static bool logged = false;
    if (!logged) {
        logged = true;
        Log("xr: recurso desembrulhado %llux%u DXGI %d", rd.Width, rd.Height, rd.Format);
    }
    bool copied = false;
    if (g_mode == 2 && EnsureSwapchain(rd)) {
        // acquire/release nao correm junto com o xrEndFrame da thread XR
        EnterCriticalSection(&g_lock);
        copied = CopyToSwapchain(res.Get());
        LeaveCriticalSection(&g_lock);
    }
    // A fence diz ao 9On12 quando a fila terminou de ler o recurso.
    g_queue->Signal(g_fence.Get(), ++g_fenceValue);
    ID3D12Fence* fences[] = {g_fence.Get()};
    UINT64 values[] = {g_fenceValue};
    hr = g_on12->ReturnUnderlyingResource(g_stage, 1, values, fences);
    if (FAILED(hr)) {
        Fail("ReturnUnderlyingResource", hr);
        return;
    }
    if (copied) {
        EnterCriticalSection(&g_lock);
        g_imageReady = true;
        LeaveCriticalSection(&g_lock);
    }
}

}  // namespace

void Load(HMODULE self) {
    InitializeCriticalSection(&g_lock);
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(self, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    char* dot = strrchr(path, '.');
    if (!dot || dot + 5 > path + MAX_PATH) return;
    strcpy_s(dot, path + MAX_PATH - dot, ".ini");
    g_mode = GetPrivateProfileIntA("XR", "Mode", 2, path);
    g_testColor = GetPrivateProfileIntA("XR", "TestColor", 0, path);
    g_quadW = GetPrivateProfileIntA("XR", "ScreenWidthCm", 240, path) / 100.0f;
    g_quadDist = GetPrivateProfileIntA("XR", "ScreenDistCm", 200, path) / 100.0f;
    g_recenterKey = GetPrivateProfileIntA("XR", "RecenterKey", VK_F10, path);
    Log("xr: Mode=%d TestColor=%d quad %.2f m a %.2f m, recentrar=0x%x", g_mode, g_testColor, g_quadW,
        g_quadDist, g_recenterKey);
}

IDirect3D9* Create9(UINT sdk) {
    if ((g_mode != 1 && g_mode != 2) || !Ready()) return nullptr;
    using Create9On12Fn = IDirect3D9*(WINAPI*)(UINT, D3D9ON12_ARGS*, UINT);
    auto create = reinterpret_cast<Create9On12Fn>(
        GetProcAddress(GetModuleHandleA("d3d9.dll"), "Direct3DCreate9On12"));
    if (!create) {
        Log("xr: d3d9.dll sem Direct3DCreate9On12");
        return nullptr;
    }
    D3D9ON12_ARGS args{};
    args.Enable9On12 = TRUE;
    args.pD3D12Device = g_dev.Get();
    args.ppD3D12Queues[0] = g_queue.Get();
    args.NumQueues = 1;
    IDirect3D9* d3d = create(sdk, &args, 1);
    Log("xr: Direct3DCreate9On12(%u) -> %p", sdk, d3d);
    return d3d;
}

void OnPresent(IDirect3DDevice9* dev) {
    if (!g_dev || g_failed || (g_mode == 2 && !g_sessRunning)) return;
    if (dev != g_owner && !BindDevice(dev)) return;
    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    Deliver();
    QueryPerformanceCounter(&t1);
    static double sum = 0;
    static long count = 0;
    sum += (t1.QuadPart - t0.QuadPart) * 1000.0 / freq.QuadPart;
    if (++count == 375) {  // ~5 s a 75 fps
        Log("xr: ponte %.2f ms por quadro (%ld quadros)", sum / count, count);
        sum = 0;
        count = 0;
    }
}

void ReleaseDevice() {
    if (g_stageSurf) g_stageSurf->Release();
    if (g_stage) g_stage->Release();
    if (g_on12) g_on12->Release();
    g_stageSurf = nullptr;
    g_stage = nullptr;
    g_on12 = nullptr;
    g_owner = nullptr;
}

void Shutdown() {
    if (!g_inst) return;
    g_quit = true;
    if (g_thread) {
        if (WaitForSingleObject(g_thread, 3000) != WAIT_OBJECT_0) {
            Log("xr: thread OpenXR nao terminou; sessao deixada aberta");
            return;
        }
        CloseHandle(g_thread);
        g_thread = nullptr;
    }
    XrResult session = g_sess ? xrDestroySession(g_sess) : XR_SUCCESS;
    XrResult instance = xrDestroyInstance(g_inst);
    g_sess = XR_NULL_HANDLE;
    g_inst = XR_NULL_HANDLE;
    Log("xr: xrDestroySession -> %d, xrDestroyInstance -> %d", static_cast<int>(session),
        static_cast<int>(instance));
}

}  // namespace xr
