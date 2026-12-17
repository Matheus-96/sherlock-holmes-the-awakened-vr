// Tela de cinema (#20, #21): D3D9 -> D3D9On12 -> D3D12 -> OpenXR (VDXR 32-bit). Adaptada do coc-vr.
// A textura entregue tem o dobro da largura do backbuffer: olho esquerdo na metade esquerda, direito
// na direita (#38). Painel e vista mono usam so a metade esquerda. Dois caminhos de copia:
// direto (Decouple=0): a thread do jogo copia para o swapchain, como na 4.1; separado (Decouple=1):
// a thread do jogo so copia para uma textura D3D12 nossa e a thread XR leva dela para o swapchain.
#include "xr.h"
#include "log.h"
#include "subsart.h"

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
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace xr {
namespace {

int g_mode = 2, g_testColor = 0, g_recenterKey = VK_F10, g_curveKey = VK_F7, g_pathKey = VK_F8;
int g_refresh = 72, g_roundtrip = 1, g_dumpEyes = 0;
std::atomic<bool> g_dump{false};
float g_quadW = 2.4f, g_quadDist = 2.0f;
char g_dir[MAX_PATH] = "";  // pasta do .asi, com a barra
std::atomic<bool> g_decouple{true}, g_curved{true};  // alternados em jogo pela thread XR
bool g_cylExt = false;

// Lista de copia com allocators em anel e fence propria. Uma por thread: nada aqui e compartilhado.
struct CopyCtx {
    static const int kSlots = 3;
    ComPtr<ID3D12CommandAllocator> alloc[kSlots];
    UINT64 done[kSlots] = {};
    ComPtr<ID3D12GraphicsCommandList> cl;
    ComPtr<ID3D12Fence> fence;
    HANDLE event = nullptr;
    UINT64 value = 0;
    int slot = 0;
};

ComPtr<ID3D12Device> g_dev;
ComPtr<ID3D12CommandQueue> g_queue;  // as duas threads submetem; a ordem da fila sincroniza a GPU
CopyCtx g_game, g_xrCopy;

// textura publicada pelo jogo para a thread XR (g_pubLock, sempre curto)
CRITICAL_SECTION g_pubLock;
ComPtr<ID3D12Resource> g_inter;
UINT64 g_serial = 0;
FrameTag g_interTag;  // o que g_inter contem (g_pubLock)
FrameTag g_chainTag;  // o que a imagem solta no swapchain contem (g_lock)

// pose da cabeca, publicada pela thread XR (g_poseLock, sempre curto)
CRITICAL_SECTION g_poseLock;
Head g_head;
ULONGLONG g_headAt = 0;  // 0 = sem pose valida
std::atomic<bool> g_headBroken{false};  // o runtime recusou a projecao: a camera tambem para de seguir
std::atomic<bool> g_headWanted{false};  // o jogo ja pediu a cabeca: hora de fixar a referencia

// controles Touch (#39): acoes criadas na init, lidas pela thread XR, publicadas sob g_poseLock
XrActionSet g_actionSet = XR_NULL_HANDLE;
XrAction g_aPose = XR_NULL_HANDLE, g_aGrip = XR_NULL_HANDLE, g_aTrigger = XR_NULL_HANDLE,
         g_aStick = XR_NULL_HANDLE, g_aStickClick = XR_NULL_HANDLE, g_aX = XR_NULL_HANDLE,
         g_aY = XR_NULL_HANDLE, g_aA = XR_NULL_HANDLE, g_aB = XR_NULL_HANDLE, g_aMenu = XR_NULL_HANDLE;
XrPath g_hands[2] = {};
XrSpace g_handSpace[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE};
XrAction g_aAim = XR_NULL_HANDLE;  // #40: pose aim (o raio do ponteiro)
XrSpace g_aimSpace[2] = {XR_NULL_HANDLE, XR_NULL_HANDLE};
headmath::Pose g_aimLocal[2];  // so a thread XR
bool g_aimValid[2] = {};
bool g_actionsOk = false;
Controls g_controls;        // g_poseLock
ULONGLONG g_controlsAt = 0;  // g_poseLock; 0 = sem leitura
std::atomic<bool> g_recenterAsked{false};  // segurar Menu recentra (o F10 nao e alcancavel no headset)

// tempos por etapa, em ms
enum Stage { kStretch, kUnwrap, kLock, kAcquire, kWaitImage, kFence, kSubmit, kRelease, kReturn, kTotal, kStages };
const char* const kStageNames[kStages] = {"stretch", "unwrap", "lock",    "acquire", "waitimg",
                                          "fence",   "submit", "release", "return",  "total"};
struct Stats {
    double sum[kStages] = {}, max[kStages] = {};
    long n = 0;
    void Add(Stage s, double ms) {
        sum[s] += ms;
        if (ms > max[s]) max[s] = ms;
    }
    // " nome=media/maximo" das etapas que tiveram tempo
    void Format(char* out, size_t size) const {
        out[0] = 0;
        for (int i = 0; i < kStages; ++i) {
            if (!n || max[i] <= 0) continue;
            const size_t len = strlen(out);
            snprintf(out + len, size - len, " %s=%.2f/%.1f", kStageNames[i], sum[i] / n, max[i]);
        }
    }
};
Stats g_gameStats, g_xrStats;  // cada uma so da sua thread

struct Timer {
    LARGE_INTEGER freq, last;
    Timer() {
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&last);
    }
    double Lap() {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        const double ms = (now.QuadPart - last.QuadPart) * 1000.0 / freq.QuadPart;
        last = now;
        return ms;
    }
};

XrInstance g_inst = XR_NULL_HANDLE;
XrSystemId g_sys = 0;
XrSession g_sess = XR_NULL_HANDLE;
XrSpace g_local = XR_NULL_HANDLE, g_view = XR_NULL_HANDLE;
PFN_xrGetDisplayRefreshRateFB g_getRate = nullptr;
PFN_xrEnumerateDisplayRefreshRatesFB g_enumRates = nullptr;
PFN_xrRequestDisplayRefreshRateFB g_reqRate = nullptr;

HANDLE g_thread = nullptr;
std::atomic<bool> g_quit{false}, g_sessRunning{false};

// swapchain do painel: criado e preenchido pela thread que copia (jogo ou XR), sempre sob g_lock
CRITICAL_SECTION g_lock;
XrSwapchain g_chain = XR_NULL_HANDLE;
std::vector<XrSwapchainImageD3D12KHR> g_images;
uint32_t g_chainW = 0, g_chainH = 0;
bool g_imageReady = false, g_acquired = false;
uint32_t g_index = 0;
long g_timeouts = 0;

// por device D3D9 (o jogo cria o device duas vezes): so a thread do jogo mexe
IDirect3DDevice9* g_owner = nullptr;
IDirect3DDevice9On12* g_on12 = nullptr;
IDirect3DTexture9* g_stage = nullptr;
IDirect3DSurface9* g_stageSurf = nullptr;
std::atomic<bool> g_failed{false};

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
bool InitCtx(CopyCtx& c) {
    HRESULT hr = S_OK;
    for (auto& a : c.alloc)
        if (SUCCEEDED(hr)) hr = g_dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&a));
    if (FAILED(hr) ||
        FAILED(hr = g_dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, c.alloc[0].Get(), nullptr,
                                             IID_PPV_ARGS(&c.cl))) ||
        FAILED(hr = g_dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&c.fence))))
        return Fail("lista/fence D3D12", hr);
    c.cl->Close();
    c.event = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    return true;
}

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
    if (FAILED(hr = g_dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&g_queue)))) return Fail("fila D3D12", hr);
    if (!InitCtx(g_game) || !InitCtx(g_xrCopy)) return false;
    Log("xr: D3D12 no adaptador \"%ls\", FL minimo 0x%x", desc.Description, static_cast<unsigned>(level));
    return true;
}

bool WaitFor(CopyCtx& c, UINT64 value) {
    if (c.fence->GetCompletedValue() >= value) return true;
    c.fence->SetEventOnCompletion(value, c.event);
    return WaitForSingleObject(c.event, 2000) == WAIT_OBJECT_0;
}

// Abre a lista no proximo slot do anel (espera a GPU largar o allocator).
bool Begin(CopyCtx& c) {
    c.slot = (c.slot + 1) % CopyCtx::kSlots;
    if (!WaitFor(c, c.done[c.slot])) return Fail("fence de copia", E_FAIL);
    c.alloc[c.slot]->Reset();
    c.cl->Reset(c.alloc[c.slot].Get(), nullptr);
    return true;
}

bool Submit(CopyCtx& c) {
    HRESULT hr = c.cl->Close();
    if (FAILED(hr)) return Fail("lista de copia", hr);
    ID3D12CommandList* lists[] = {c.cl.Get()};
    g_queue->ExecuteCommandLists(1, lists);
    g_queue->Signal(c.fence.Get(), ++c.value);
    c.done[c.slot] = c.value;
    return true;
}

// dst sai e volta para "state"; src em COMMON e promovido a COPY_SOURCE e decai sozinho.
void RecordCopy(ID3D12GraphicsCommandList* cl, ID3D12Resource* dst, ID3D12Resource* src,
                D3D12_RESOURCE_STATES state) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = dst;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = state;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
    cl->ResourceBarrier(1, &b);
    cl->CopyResource(dst, src);
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    b.Transition.StateAfter = state;
    cl->ResourceBarrier(1, &b);
}

// ---------------------------------------------------------------- legenda (#40)
// Quad no espaco LOCAL, como a fase 11 do coc-vr: ~1,2 m a frente, ~20 graus abaixo do horizonte. Segue a
// posicao da cabeca na hora; no giro, so depois de FollowDeg, deslizando ate a frente. A imagem e
// refeita (GDI) quando o texto muda. So a thread XR mexe no swapchain e no upload.
CRITICAL_SECTION g_subLock;
std::wstring g_subText;  // g_subLock
unsigned g_subSerial = 0;  // g_subLock
bool g_subOn = true;
float g_subDist = 1.2f, g_subPitch = 20, g_subW = 0.9f, g_subFollow = 30;
std::atomic<bool> g_subFailed{false};
XrSwapchain g_subChain = XR_NULL_HANDLE;
std::vector<XrSwapchainImageD3D12KHR> g_subImages;
ComPtr<ID3D12Resource> g_subUp;

char g_ini[MAX_PATH] = "";

void ReadSubtitleIni() {
    g_subOn = GetPrivateProfileIntA("Subtitles", "Enable", 1, g_ini) != 0;
    g_subDist = GetPrivateProfileIntA("Subtitles", "DistanceCm", 120, g_ini) / 100.0f;
    g_subPitch = static_cast<float>(static_cast<int>(GetPrivateProfileIntA("Subtitles", "PitchDeg", 20, g_ini)));
    g_subW = GetPrivateProfileIntA("Subtitles", "WidthCm", 90, g_ini) / 100.0f;
    g_subFollow = static_cast<float>(GetPrivateProfileIntA("Subtitles", "FollowDeg", 30, g_ini));
    Log("xr: legenda Enable=%d %.2f m, %.0f graus abaixo, %.2f m de largura, segue o giro depois de %.0f graus",
        g_subOn, g_subDist, g_subPitch, g_subW, g_subFollow);
}

// [Subtitles] relido com o jogo aberto quando o shvr.ini muda (no maximo uma vez por segundo)
void WatchSubtitleIni() {
    static ULONGLONG checked = 0;
    static FILETIME seen{};
    const ULONGLONG now = GetTickCount64();
    if (now - checked < 1000) return;
    checked = now;
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExA(g_ini, GetFileExInfoStandard, &a)) return;
    if (CompareFileTime(&a.ftLastWriteTime, &seen) == 0) return;
    const bool first = seen.dwLowDateTime == 0 && seen.dwHighDateTime == 0;
    seen = a.ftLastWriteTime;
    if (!first) ReadSubtitleIni();
}

bool UploadSubtitle(const std::vector<unsigned char>& rgba) {
    const UINT pitch = subsart::kW * 4;  // multiplo de 256
    if (!g_subChain) {
        XrSwapchainCreateInfo c{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        c.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
        c.format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        c.sampleCount = 1;
        c.width = subsart::kW;
        c.height = subsart::kH;
        c.faceCount = c.arraySize = c.mipCount = 1;
        if (!Ok(xrCreateSwapchain(g_sess, &c, &g_subChain), "xrCreateSwapchain (legenda)")) return false;
        uint32_t n = 0;
        xrEnumerateSwapchainImages(g_subChain, 0, &n, nullptr);
        g_subImages.assign(n, {XR_TYPE_SWAPCHAIN_IMAGE_D3D12_KHR});
        xrEnumerateSwapchainImages(g_subChain, n, &n,
                                   reinterpret_cast<XrSwapchainImageBaseHeader*>(g_subImages.data()));
        D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_UPLOAD};
        D3D12_RESOURCE_DESC bd{};
        bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bd.Width = static_cast<UINT64>(pitch) * subsart::kH;
        bd.Height = bd.DepthOrArraySize = bd.MipLevels = 1;
        bd.SampleDesc.Count = 1;
        bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(g_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ,
                                                  nullptr, IID_PPV_ARGS(&g_subUp))))
            return false;
    }
    uint32_t idx = 0;
    XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = 100 * 1000000LL;
    if (XR_FAILED(xrAcquireSwapchainImage(g_subChain, &ai, &idx))) return false;
    if (xrWaitSwapchainImage(g_subChain, &wi) != XR_SUCCESS) return false;
    unsigned char* px = nullptr;
    const bool mapped = SUCCEEDED(g_subUp->Map(0, nullptr, reinterpret_cast<void**>(&px)));
    if (mapped) {
        memcpy(px, rgba.data(), rgba.size());
        g_subUp->Unmap(0, nullptr);
    }
    bool ok = mapped && Begin(g_xrCopy);
    if (ok) {
        ID3D12GraphicsCommandList* cl = g_xrCopy.cl.Get();
        ID3D12Resource* dst = g_subImages[idx].texture;
        D3D12_RESOURCE_BARRIER b{};
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition.pResource = dst;
        b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
        cl->ResourceBarrier(1, &b);
        D3D12_TEXTURE_COPY_LOCATION d{}, src{};
        d.pResource = dst;
        d.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        src.pResource = g_subUp.Get();
        src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src.PlacedFootprint.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, static_cast<UINT>(subsart::kW),
                                         static_cast<UINT>(subsart::kH), 1, pitch};
        cl->CopyTextureRegion(&d, 0, 0, 0, &src, nullptr);
        b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        b.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        cl->ResourceBarrier(1, &b);
        // o buffer de upload e unico: a copia termina antes de ele ser reescrito
        ok = Submit(g_xrCopy) && WaitFor(g_xrCopy, g_xrCopy.value);
    }
    XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    xrReleaseSwapchainImage(g_subChain, &ri);
    return ok;
}

// false = nada a mostrar neste quadro. "head" e a pose da cabeca no espaco LOCAL.
bool SubtitleLayer(const headmath::Pose& head, XrTime t, XrCompositionLayerQuad& q) {
    static unsigned done = ~0u;
    static float yaw = 0;
    static bool shown = false, following = false;
    static XrTime last = 0;
    const float dt = last ? static_cast<float>(std::fmin(0.1, (t - last) * 1e-9)) : 0.0f;
    last = t;
    WatchSubtitleIni();
    std::wstring text;
    unsigned serial;
    EnterCriticalSection(&g_subLock);
    text = g_subText;
    serial = g_subSerial;
    LeaveCriticalSection(&g_subLock);
    if (!g_subOn || g_subFailed || text.empty()) {
        shown = false;
        return false;
    }
    float f[3];
    const float back[3] = {0, 0, 1};
    headmath::Rotate(head.q, back, f);  // tras da cabeca; a frente e -f
    const bool level = f[0] * f[0] + f[2] * f[2] > 0.05f;  // olhando quase na vertical: o yaw nao vale
    const float headYaw = level ? std::atan2(f[0], f[2]) : yaw;
    if (!shown) {
        yaw = headYaw;
        following = false;
    }
    float diff = headYaw - yaw;
    while (diff > 3.14159265f) diff -= 6.2831853f;
    while (diff < -3.14159265f) diff += 6.2831853f;
    if (std::fabs(diff) > g_subFollow / 57.29578f) following = true;
    if (following) {
        yaw += diff * (1.0f - std::exp(-4.0f * dt));
        if (std::fabs(diff) < 0.05f) following = false;
    }
    if (serial != done) {
        std::vector<unsigned char> img;
        if (!subsart::Render(text.c_str(), img) || !UploadSubtitle(img)) {
            g_subFailed = true;
            Log("xr: legenda desligada (falha ao criar a imagem)");
            return false;
        }
        static bool logged = false;
        if (!logged) {
            logged = true;
            Log("xr: legenda pronta");
        }
        done = serial;
    }
    shown = true;
    const float p = g_subPitch / 57.29578f, hd = g_subDist * std::cos(p);
    q = {XR_TYPE_COMPOSITION_LAYER_QUAD};
    q.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    q.space = g_local;
    q.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
    q.subImage.swapchain = g_subChain;
    q.subImage.imageRect = {{0, 0}, {subsart::kW, subsart::kH}};
    // yaw (Y) e inclinacao (X), de frente para a cabeca
    const float cy = std::cos(yaw / 2), sy = std::sin(yaw / 2), cp = std::cos(-p / 2), sp = std::sin(-p / 2);
    q.pose.orientation = {cy * sp, sy * cp, -sy * sp, cy * cp};
    q.pose.position = {head.p[0] - std::sin(yaw) * hd, head.p[1] - g_subDist * std::sin(p),
                       head.p[2] - std::cos(yaw) * hd};
    q.size = {g_subW, g_subW * subsart::kH / subsart::kW};
    return true;
}

// ---------------------------------------------------------------- swapchain (sob g_lock)
bool EnsureSwapchain(const D3D12_RESOURCE_DESC& d) {
    const uint32_t w = static_cast<uint32_t>(d.Width), h = d.Height;
    if (g_chain && g_chainW == w && g_chainH == h) return true;
    if (g_chain) {
        g_imageReady = false;
        g_acquired = false;
        // as duas fences podem ter copia pendente para o swapchain antigo
        g_queue->Signal(g_xrCopy.fence.Get(), ++g_xrCopy.value);
        WaitFor(g_xrCopy, g_xrCopy.value);
        xrDestroySwapchain(g_chain);
        g_chain = XR_NULL_HANDLE;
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
    g_chain = chain;
    g_chainW = w;
    g_chainH = h;
    Log("xr: swapchain %ux%u formato %lld, %u imagens", w, h, format, n);
    return true;
}

// Copia src para a proxima imagem do swapchain. false = este quadro ficou de fora.
// Com "published", a etiqueta sai junto com a copia sob g_pubLock: a fila da GPU fica na mesma ordem
// das publicacoes do jogo, entao a imagem nunca leva a pose de outro quadro.
bool CopyToSwapchain(CopyCtx& c, ID3D12Resource* src, Stats& st, Timer& t, FrameTag* published = nullptr) {
    if (!g_acquired) {
        XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        if (!Ok(xrAcquireSwapchainImage(g_chain, &ai, &g_index), "xrAcquireSwapchainImage"))
            return Fail("imagem do swapchain", E_FAIL);
        g_acquired = true;
    }
    st.Add(kAcquire, t.Lap());
    XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = 100 * 1000000LL;
    const XrResult r = xrWaitSwapchainImage(g_chain, &wi);
    st.Add(kWaitImage, t.Lap());
    if (r == XR_TIMEOUT_EXPIRED) {  // engasgo (carga): a imagem continua adquirida, tenta no proximo
        if (g_timeouts++ < 10) Log("xr: xrWaitSwapchainImage expirou; quadro pulado");
        return false;
    }
    if (!Ok(r, "xrWaitSwapchainImage")) return Fail("imagem do swapchain", E_FAIL);
    if (!Begin(c)) return false;
    st.Add(kFence, t.Lap());
    RecordCopy(c.cl.Get(), g_images[g_index].texture, src, D3D12_RESOURCE_STATE_RENDER_TARGET);
    if (published) EnterCriticalSection(&g_pubLock);
    const bool submitted = Submit(c);
    if (published) {
        *published = g_interTag;
        LeaveCriticalSection(&g_pubLock);
    }
    if (!submitted) return false;
    st.Add(kSubmit, t.Lap());
    XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    g_acquired = false;
    const bool ok = Ok(xrReleaseSwapchainImage(g_chain, &ri), "xrReleaseSwapchainImage");
    st.Add(kRelease, t.Lap());
    return ok;
}

// Thread XR, caminho separado: leva o ultimo quadro publicado para o swapchain.
void CopyPublished() {
    static ComPtr<ID3D12Resource> held;  // segura a textura ate a GPU terminar a copia anterior
    static UINT64 last = 0;
    EnterCriticalSection(&g_pubLock);
    ComPtr<ID3D12Resource> src = g_inter;
    const UINT64 serial = g_serial;
    LeaveCriticalSection(&g_pubLock);
    if (!src || serial == last || g_failed) return;
    Timer t, total;
    EnterCriticalSection(&g_lock);
    g_xrStats.Add(kLock, t.Lap());
    FrameTag tag;
    if (EnsureSwapchain(src->GetDesc()) && CopyToSwapchain(g_xrCopy, src.Get(), g_xrStats, t, &tag)) {
        g_chainTag = tag;
        g_imageReady = true;
        last = serial;
        if (held && held != src) WaitFor(g_xrCopy, g_xrCopy.value);
        held = src;
        g_xrStats.Add(kTotal, total.Lap());
        ++g_xrStats.n;
    }
    LeaveCriticalSection(&g_lock);
}

// ---------------------------------------------------------------- controles Touch (#39)
XrPath P(const char* s) {
    XrPath p = XR_NULL_PATH;
    xrStringToPath(g_inst, s, &p);
    return p;
}

bool MakeAction(const char* name, XrActionType type, bool bothHands, XrAction* out) {
    XrActionCreateInfo ci{XR_TYPE_ACTION_CREATE_INFO};
    strcpy_s(ci.actionName, name);
    strcpy_s(ci.localizedActionName, name);
    ci.actionType = type;
    if (bothHands) {
        ci.countSubactionPaths = 2;
        ci.subactionPaths = g_hands;
    }
    return Ok(xrCreateAction(g_actionSet, &ci, out), name);
}

// Acoes e sugestao de bindings para o Touch; os espacos do grip. Falha = segue sem controles.
bool InitActions() {
    XrActionSetCreateInfo si{XR_TYPE_ACTION_SET_CREATE_INFO};
    strcpy_s(si.actionSetName, "gameplay");
    strcpy_s(si.localizedActionSetName, "Gameplay");
    if (!Ok(xrCreateActionSet(g_inst, &si, &g_actionSet), "xrCreateActionSet")) return false;
    g_hands[0] = P("/user/hand/left");
    g_hands[1] = P("/user/hand/right");
    if (!MakeAction("hand_pose", XR_ACTION_TYPE_POSE_INPUT, true, &g_aPose) ||
        !MakeAction("aim_pose", XR_ACTION_TYPE_POSE_INPUT, true, &g_aAim) ||
        !MakeAction("grip", XR_ACTION_TYPE_FLOAT_INPUT, true, &g_aGrip) ||
        !MakeAction("trigger", XR_ACTION_TYPE_FLOAT_INPUT, true, &g_aTrigger) ||
        !MakeAction("stick", XR_ACTION_TYPE_VECTOR2F_INPUT, true, &g_aStick) ||
        !MakeAction("stick_click", XR_ACTION_TYPE_BOOLEAN_INPUT, true, &g_aStickClick) ||
        !MakeAction("button_x", XR_ACTION_TYPE_BOOLEAN_INPUT, false, &g_aX) ||
        !MakeAction("button_y", XR_ACTION_TYPE_BOOLEAN_INPUT, false, &g_aY) ||
        !MakeAction("button_a", XR_ACTION_TYPE_BOOLEAN_INPUT, false, &g_aA) ||
        !MakeAction("button_b", XR_ACTION_TYPE_BOOLEAN_INPUT, false, &g_aB) ||
        !MakeAction("button_menu", XR_ACTION_TYPE_BOOLEAN_INPUT, false, &g_aMenu))
        return false;
    const struct { XrAction a; const char* path; } b[] = {
        {g_aPose, "/user/hand/left/input/grip/pose"},      {g_aPose, "/user/hand/right/input/grip/pose"},
        {g_aAim, "/user/hand/left/input/aim/pose"},        {g_aAim, "/user/hand/right/input/aim/pose"},
        {g_aGrip, "/user/hand/left/input/squeeze/value"},  {g_aGrip, "/user/hand/right/input/squeeze/value"},
        {g_aTrigger, "/user/hand/left/input/trigger/value"}, {g_aTrigger, "/user/hand/right/input/trigger/value"},
        {g_aStick, "/user/hand/left/input/thumbstick"},    {g_aStick, "/user/hand/right/input/thumbstick"},
        {g_aStickClick, "/user/hand/left/input/thumbstick/click"},
        {g_aStickClick, "/user/hand/right/input/thumbstick/click"},
        {g_aX, "/user/hand/left/input/x/click"},           {g_aY, "/user/hand/left/input/y/click"},
        {g_aA, "/user/hand/right/input/a/click"},          {g_aB, "/user/hand/right/input/b/click"},
        {g_aMenu, "/user/hand/left/input/menu/click"},
    };
    XrActionSuggestedBinding sb[sizeof(b) / sizeof(b[0])];
    for (size_t i = 0; i < sizeof(b) / sizeof(b[0]); ++i) sb[i] = {b[i].a, P(b[i].path)};
    XrInteractionProfileSuggestedBinding ps{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    ps.interactionProfile = P("/interaction_profiles/oculus/touch_controller");
    ps.countSuggestedBindings = static_cast<uint32_t>(sizeof(sb) / sizeof(sb[0]));
    ps.suggestedBindings = sb;
    if (!Ok(xrSuggestInteractionProfileBindings(g_inst, &ps), "bindings do Touch")) return false;
    for (int h = 0; h < 2; ++h) {
        XrActionSpaceCreateInfo ai{XR_TYPE_ACTION_SPACE_CREATE_INFO};
        ai.action = g_aPose;
        ai.subactionPath = g_hands[h];
        ai.poseInActionSpace.orientation.w = 1;
        if (!Ok(xrCreateActionSpace(g_sess, &ai, &g_handSpace[h]), "espaco da mao")) return false;
        ai.action = g_aAim;
        if (!Ok(xrCreateActionSpace(g_sess, &ai, &g_aimSpace[h]), "espaco do ponteiro")) return false;
    }
    XrSessionActionSetsAttachInfo at{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    at.countActionSets = 1;
    at.actionSets = &g_actionSet;
    if (!Ok(xrAttachSessionActionSets(g_sess, &at), "xrAttachSessionActionSets")) return false;
    Log("xr: controles Touch prontos (acoes e bindings do oculus/touch_controller)");
    return true;
}

float ReadFloat(XrAction a, XrPath sub) {
    XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
    gi.action = a;
    gi.subactionPath = sub;
    XrActionStateFloat st{XR_TYPE_ACTION_STATE_FLOAT};
    return XR_SUCCEEDED(xrGetActionStateFloat(g_sess, &gi, &st)) && st.isActive ? st.currentState : 0;
}

bool ReadBool(XrAction a, XrPath sub) {
    XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
    gi.action = a;
    gi.subactionPath = sub;
    XrActionStateBoolean st{XR_TYPE_ACTION_STATE_BOOLEAN};
    return XR_SUCCEEDED(xrGetActionStateBoolean(g_sess, &gi, &st)) && st.isActive && st.currentState;
}

// Le os controles e as maos no tempo previsto; as maos vao com a mesma referencia da cabeca.
void PublishControls(XrTime t, float refYaw, const float* refPos, bool haveRef) {
    if (!g_actionsOk) return;
    XrActiveActionSet active{g_actionSet, XR_NULL_PATH};
    XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
    sync.countActiveActionSets = 1;
    sync.activeActionSets = &active;
    const XrResult r = xrSyncActions(g_sess, &sync);  // XR_SESSION_NOT_FOCUSED e sucesso: tudo inativo
    if (XR_FAILED(r)) return;
    float an[2][2] = {};
    bool b[kButtons] = {};
    Hand hands[2];
    for (int h = 0; h < 2; ++h) {
        an[h][0] = ReadFloat(g_aGrip, g_hands[h]);
        an[h][1] = ReadFloat(g_aTrigger, g_hands[h]);
        XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
        gi.action = g_aStick;
        gi.subactionPath = g_hands[h];
        XrActionStateVector2f st{XR_TYPE_ACTION_STATE_VECTOR2F};
        if (XR_SUCCEEDED(xrGetActionStateVector2f(g_sess, &gi, &st)) && st.isActive) {
            g_controls.stick[h][0] = st.currentState.x;
            g_controls.stick[h][1] = st.currentState.y;
        } else {
            g_controls.stick[h][0] = g_controls.stick[h][1] = 0;
        }
        b[h ? kStickR : kStickL] = ReadBool(g_aStickClick, g_hands[h]);
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
        const XrSpaceLocationFlags need =
            XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        if (haveRef && XR_SUCCEEDED(xrLocateSpace(g_handSpace[h], g_local, t, &loc)) &&
            (loc.locationFlags & need) == need) {
            const XrQuaternionf& q = loc.pose.orientation;
            const XrVector3f& p = loc.pose.position;
            const headmath::Pose local{{q.x, q.y, q.z, q.w}, {p.x, p.y, p.z}};
            hands[h].rel = headmath::Relative(local, refYaw, refPos);
            hands[h].valid = true;
        }
        XrSpaceLocation aim{XR_TYPE_SPACE_LOCATION};
        g_aimValid[h] = XR_SUCCEEDED(xrLocateSpace(g_aimSpace[h], g_local, t, &aim)) &&
                        (aim.locationFlags & need) == need;
        if (g_aimValid[h]) {
            const XrQuaternionf& q = aim.pose.orientation;
            const XrVector3f& p = aim.pose.position;
            g_aimLocal[h] = {{q.x, q.y, q.z, q.w}, {p.x, p.y, p.z}};
        }
    }
    b[kX] = ReadBool(g_aX, XR_NULL_PATH);
    b[kY] = ReadBool(g_aY, XR_NULL_PATH);
    b[kA] = ReadBool(g_aA, XR_NULL_PATH);
    b[kB] = ReadBool(g_aB, XR_NULL_PATH);
    b[kMenu] = ReadBool(g_aMenu, XR_NULL_PATH);
    // gatilho e grip: aperta acima de 0,6 e solta abaixo de 0,4
    const Button analog[2][2] = {{kGripL, kTriggerL}, {kGripR, kTriggerR}};
    for (int h = 0; h < 2; ++h)
        for (int k = 0; k < 2; ++k) {
            const bool was = g_controls.down[analog[h][k]];
            b[analog[h][k]] = was ? an[h][k] > 0.4f : an[h][k] > 0.6f;
        }
    // segurar Menu 1 s recentra
    static ULONGLONG menuSince = 0;
    static bool menuRecentered = false;
    if (b[kMenu]) {
        if (!menuSince) menuSince = GetTickCount64(), menuRecentered = false;
        if (!menuRecentered && GetTickCount64() - menuSince >= 1000) {
            menuRecentered = true;
            g_recenterAsked = true;
        }
    } else {
        menuSince = 0;
    }
    EnterCriticalSection(&g_poseLock);
    for (int i = 0; i < kButtons; ++i) {
        if (b[i] && !g_controls.down[i]) ++g_controls.presses[i];
        g_controls.down[i] = b[i];
    }
    for (int h = 0; h < 2; ++h) {
        g_controls.grip[h] = an[h][0];
        g_controls.trigger[h] = an[h][1];
        g_head.hand[h] = hands[h];
    }
    g_controlsAt = GetTickCount64();
    LeaveCriticalSection(&g_poseLock);
}

// ---------------------------------------------------------------- thread OpenXR
void SetupRefreshRate() {
    if (!g_getRate) return;
    if (g_enumRates) {
        uint32_t n = 0;
        g_enumRates(g_sess, 0, &n, nullptr);
        std::vector<float> rates(n);
        g_enumRates(g_sess, n, &n, rates.data());
        char list[128] = "";
        bool has = false;
        for (float f : rates) {
            const size_t len = strlen(list);
            snprintf(list + len, sizeof(list) - len, " %.0f", f);
            has |= std::fabs(f - g_refresh) < 0.5f;
        }
        Log("xr: taxas anunciadas:%s", list);
        if (g_refresh && !has) Log("xr: %d Hz nao anunciado; pedido nao feito", g_refresh);
        if (has && g_reqRate)
            Ok(g_reqRate(g_sess, static_cast<float>(g_refresh)), "xrRequestDisplayRefreshRateFB");
    }
    float hz = 0;
    if (XR_SUCCEEDED(g_getRate(g_sess, &hz))) Log("xr: taxa do headset %.0f Hz", hz);
}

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
                    SetupRefreshRate();
                }
            } else if (s->state == XR_SESSION_STATE_STOPPING) {
                g_sessRunning = false;
                Ok(xrEndSession(g_sess), "xrEndSession");
            } else if (s->state == XR_SESSION_STATE_EXITING ||
                       s->state == XR_SESSION_STATE_LOSS_PENDING) {
                g_sessRunning = false;
                *exited = true;
            }
        } else if (ev.type == XR_TYPE_EVENT_DATA_DISPLAY_REFRESH_RATE_CHANGED_FB) {
            auto* r = reinterpret_cast<XrEventDataDisplayRefreshRateChangedFB*>(&ev);
            Log("xr: taxa mudou de %.0f para %.0f Hz", r->fromDisplayRefreshRate, r->toDisplayRefreshRate);
        }
        ev = {XR_TYPE_EVENT_DATA_BUFFER};
    }
}

// Painel a g_quadDist metros, na direcao (so yaw) em que a cabeca olha agora. "quad" e o centro do
// plano; "axis" e o centro do cilindro (a cabeca).
bool PlaceScreen(XrTime t, XrPosef* quad, XrPosef* axis) {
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
    quad->orientation = {0, std::sin(yaw / 2), 0, std::cos(yaw / 2)};
    quad->position = {loc.pose.position.x + fx * g_quadDist, loc.pose.position.y,
                      loc.pose.position.z + fz * g_quadDist};
    axis->orientation = quad->orientation;
    axis->position = loc.pose.position;
    Log("xr: painel em (%.2f %.2f %.2f), yaw %.1f graus", quad->position.x, quad->position.y,
        quad->position.z, yaw * 57.2958f);
    return true;
}

// Onde cada olho fica dentro da cabeca e o FOV dele.
void LocateEyes(XrTime t, float refYaw, const float* refPos, Head* h) {
    XrViewLocateInfo li{XR_TYPE_VIEW_LOCATE_INFO};
    li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    li.displayTime = t;
    li.space = g_view;
    XrViewState state{XR_TYPE_VIEW_STATE};
    XrView views[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
    uint32_t n = 0;
    const XrViewStateFlags need = XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT;
    if (XR_FAILED(xrLocateViews(g_sess, &li, &state, 2, &n, views)) || n != 2 ||
        (state.viewStateFlags & need) != need)
        return;
    for (int i = 0; i < 2; ++i) {
        const XrQuaternionf& q = views[i].pose.orientation;
        const XrVector3f& p = views[i].pose.position;
        const headmath::Pose inHead{{q.x, q.y, q.z, q.w}, {p.x, p.y, p.z}};
        const XrFovf& f = views[i].fov;
        Eye& e = h->eye[i];
        e.local = headmath::Chain(h->local, inHead);
        e.rel = headmath::Relative(e.local, refYaw, refPos);
        e.tan[0] = std::tan(f.angleLeft);
        e.tan[1] = std::tan(f.angleRight);
        e.tan[2] = std::tan(f.angleUp);
        e.tan[3] = std::tan(f.angleDown);
    }
    h->eyes = true;
    static bool logged = false;
    if (!logged) {
        logged = true;
        for (int i = 0; i < 2; ++i)
            Log("xr: olho %d em (%.4f %.4f %.4f) da cabeca, fov L%.1f R%.1f U%.1f D%.1f", i,
                views[i].pose.position.x, views[i].pose.position.y, views[i].pose.position.z,
                views[i].fov.angleLeft * 57.2958f, views[i].fov.angleRight * 57.2958f,
                views[i].fov.angleUp * 57.2958f, views[i].fov.angleDown * 57.2958f);
    }
}

// Publica a cabeca prevista para o proximo quadro do jogo. A referencia (yaw e posicao) so muda no
// recentrar; entrar no painel nao mexe nela.
void PublishHead(XrTime t, float* refYaw, float* refPos, bool* haveRef) {
    XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
    const XrSpaceLocationFlags need =
        XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    const bool ok = XR_SUCCEEDED(xrLocateSpace(g_view, g_local, t, &loc)) && (loc.locationFlags & need) == need;
    Head h;
    if (ok) {
        const XrQuaternionf& q = loc.pose.orientation;
        const XrVector3f& p = loc.pose.position;
        h.local = {{q.x, q.y, q.z, q.w}, {p.x, p.y, p.z}};
        if (!*haveRef && g_headWanted) {
            *refYaw = headmath::YawOfQuat(h.local.q);
            std::memcpy(refPos, h.local.p, sizeof(h.local.p));
            *haveRef = true;
            Log("xr: cabeca centrada em (%.2f %.2f %.2f), yaw %.1f graus", p.x, p.y, p.z, *refYaw * 57.2958f);
        }
        if (*haveRef) {
            h.rel = headmath::Relative(h.local, *refYaw, refPos);
            LocateEyes(t, *refYaw, refPos, &h);
        }
    }
    EnterCriticalSection(&g_poseLock);
    for (int i = 0; i < 2; ++i) h.hand[i] = g_head.hand[i];  // as maos sao de PublishControls
    g_head = h;
    g_headAt = ok && *haveRef ? GetTickCount64() : 0;
    LeaveCriticalSection(&g_poseLock);
}

// true uma vez a cada aperto
bool Pressed(int vk, bool* down) {
    const bool now = (GetAsyncKeyState(vk) & 0x8000) != 0;
    const bool edge = now && !*down;
    *down = now;
    return edge;
}

// Filtro "1 euro" (Casiez 2012): parado, corte baixo (sem tremor); rapido, corte alto (sem atraso).
struct OneEuro {
    float x = 0, dx = 0;
    bool have = false;
    static float Alpha(float cutoff, float dt) {
        const float tau = 1 / (6.2831853f * cutoff);
        return 1 / (1 + tau / dt);
    }
    float Step(float v, float dt, float minCutoff, float beta) {
        if (!have || dt <= 0) {
            have = true;
            x = v;
            dx = 0;
            return v;
        }
        const float rawDx = (v - x) / dt;
        dx += Alpha(1.0f, dt) * (rawDx - dx);
        x += Alpha(minCutoff + beta * std::fabs(dx), dt) * (v - x);
        return x;
    }
};
float g_pointerHz = 1.0f, g_pointerBeta = 4.0f;  // [Controls] PointerSmoothHz, PointerBeta

// #40: raio da pose aim de cada mao contra o painel; panel = nullptr quando o painel nao esta na tela.
void PublishPointer(const XrPosef* panel, bool cylinder, float width, float height) {
    bool hit[2] = {};
    float uv[2][2] = {};
    static OneEuro filt[2][2];
    static LARGE_INTEGER last{};
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    const float dt = last.QuadPart ? static_cast<float>(now.QuadPart - last.QuadPart) / freq.QuadPart : 0;
    last = now;
    for (int h = 0; h < 2 && panel; ++h) {
        if (!g_aimValid[h]) continue;
        const headmath::Pose& a = g_aimLocal[h];
        const float fwd[3] = {0, 0, -1};
        float d[3];
        headmath::Rotate(a.q, fwd, d);
        const headmath::Pose p{{panel->orientation.x, panel->orientation.y, panel->orientation.z,
                                panel->orientation.w},
                               {panel->position.x, panel->position.y, panel->position.z}};
        hit[h] = headmath::RayPanel(a.p, d, p, cylinder, g_quadDist, width, height, uv[h]);
        // o filtro roda em u e v; ao sair do painel ele recomeca (sem arrastar de onde parou)
        for (int k = 0; k < 2; ++k)
            if (hit[h]) uv[h][k] = filt[h][k].Step(uv[h][k], dt > 0.1f ? 0 : dt, g_pointerHz, g_pointerBeta);
            else filt[h][k].have = false;
    }
    if (!panel)
        for (auto& hand : filt)
            for (auto& f : hand) f.have = false;
    EnterCriticalSection(&g_poseLock);
    for (int h = 0; h < 2; ++h) {
        g_controls.pointer[h] = hit[h];
        g_controls.pointerUv[h][0] = uv[h][0];
        g_controls.pointerUv[h][1] = uv[h][1];
    }
    LeaveCriticalSection(&g_poseLock);
}

DWORD WINAPI XrThread(void*) {
    XrPosef pose{{0, 0, 0, 1}, {0, 0, -2}}, axis{{0, 0, 0, 1}, {0, 0, 0}};
    bool placed = false, recenterDown = false, curveDown = false, pathDown = false;
    bool exitAsked = false, exited = false;
    ULONGLONG quitAt = 0;
    XrTime last = 0;
    double sumMs = 0;
    long frames = 0, shown = 0, headShown = 0;
    float refYaw = 0, refPos[3] = {};
    bool haveRef = false, wasHead = false;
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

        if (Pressed(g_recenterKey, &recenterDown) || g_recenterAsked.exchange(false)) {
            placed = haveRef = false;
            Log("xr: recentrar");
        }
        PublishHead(fs.predictedDisplayTime + fs.predictedDisplayPeriod, &refYaw, refPos, &haveRef);
        PublishControls(fs.predictedDisplayTime + fs.predictedDisplayPeriod, refYaw, refPos, haveRef);
        if (Pressed(g_curveKey, &curveDown)) {
            g_curved = !g_curved;
            Log("xr: painel %s", g_curved && g_cylExt ? "curvo" : "plano");
        }
        if (Pressed(g_pathKey, &pathDown)) {
            g_decouple = !g_decouple;
            Log("xr: caminho de copia %s", g_decouple ? "separado" : "direto");
        }
        if (g_decouple) CopyPublished();

        XrCompositionLayerQuad quad{XR_TYPE_COMPOSITION_LAYER_QUAD};
        XrCompositionLayerCylinderKHR cyl{XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR};
        XrCompositionLayerQuad sub{XR_TYPE_COMPOSITION_LAYER_QUAD};
        const XrCompositionLayerBaseHeader* layers[2] = {};
        XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
        end.displayTime = fs.predictedDisplayTime;
        end.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        end.layers = layers;
        EnterCriticalSection(&g_lock);
        XrCompositionLayerProjection proj{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        XrCompositionLayerProjectionView views[2];
        const bool head = g_chainTag.head && !g_headBroken;
        // ao voltar ao painel, ele vai para a frente de onde a cabeca estiver olhando
        if (wasHead && !head) placed = false;
        wasHead = head;
        // cada metade do swapchain tem o tamanho do backbuffer
        const int eyeW = static_cast<int>(g_chainW / 2), eyeH = static_cast<int>(g_chainH);
        if (fs.shouldRender && g_imageReady && head) {
            // cada olho vai com a pose e o FOV usados no desenho dele
            for (int i = 0; i < 2; ++i) {
                XrCompositionLayerProjectionView& view = views[i];
                const Eye& e = g_chainTag.eye[i];
                const headmath::Pose& p = e.local;
                view = {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
                view.pose = {{p.q[0], p.q[1], p.q[2], p.q[3]}, {p.p[0], p.p[1], p.p[2]}};
                view.fov = {std::atan(e.tan[0]), std::atan(e.tan[1]), std::atan(e.tan[2]),
                            std::atan(e.tan[3])};
                view.subImage.swapchain = g_chain;
                view.subImage.imageRect = {{g_chainTag.stereo ? i * eyeW : 0, 0}, {eyeW, eyeH}};
            }
            proj.space = g_local;
            proj.viewCount = 2;
            proj.views = views;
            layers[0] = reinterpret_cast<XrCompositionLayerBaseHeader*>(&proj);
            end.layerCount = 1;
            EnterCriticalSection(&g_poseLock);
            const headmath::Pose headLocal = g_head.local;
            LeaveCriticalSection(&g_poseLock);
            if (SubtitleLayer(headLocal, fs.predictedDisplayTime, sub))
                layers[end.layerCount++] = reinterpret_cast<XrCompositionLayerBaseHeader*>(&sub);
            ++shown;
            ++headShown;
        } else if (fs.shouldRender && g_imageReady) {
            if (!placed) placed = PlaceScreen(fs.predictedDisplayTime, &pose, &axis);
            if (placed) {
                const XrRect2Di rect{{0, 0}, {eyeW, eyeH}};
                if (g_curved && g_cylExt) {
                    cyl.space = g_local;
                    cyl.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
                    cyl.subImage.swapchain = g_chain;
                    cyl.subImage.imageRect = rect;
                    cyl.pose = axis;
                    cyl.radius = g_quadDist;
                    cyl.centralAngle = 2 * std::atan(g_quadW / (2 * g_quadDist));
                    cyl.aspectRatio = static_cast<float>(eyeW) / eyeH;
                    layers[0] = reinterpret_cast<XrCompositionLayerBaseHeader*>(&cyl);
                    const float arc = cyl.radius * cyl.centralAngle;
                    PublishPointer(&axis, true, arc, arc / cyl.aspectRatio);
                } else {
                    quad.space = g_local;
                    quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
                    quad.subImage.swapchain = g_chain;
                    quad.subImage.imageRect = rect;
                    quad.pose = pose;
                    quad.size = {g_quadW, g_quadW * eyeH / eyeW};
                    layers[0] = reinterpret_cast<XrCompositionLayerBaseHeader*>(&quad);
                    PublishPointer(&pose, false, quad.size.width, quad.size.height);
                }
                end.layerCount = 1;
                ++shown;
            }
        }
        if (!(end.layerCount && layers[0] != reinterpret_cast<XrCompositionLayerBaseHeader*>(&proj)))
            PublishPointer(nullptr, false, 0, 0);  // painel fora da tela: sem ponteiro
        const bool sent = Ok(xrEndFrame(g_sess, &end), "xrEndFrame");
        LeaveCriticalSection(&g_lock);
        if (!sent) {
            if (!head || g_headBroken) break;
            g_headBroken = true;  // segue so com o painel
            Log("xr: camada de projecao recusada; vista pela cabeca so no painel");
            continue;
        }
        if (++frames == 600) {
            Log("xr: 600 quadros, %ld com imagem (%ld em projecao), periodo medio %.2f ms", shown, headShown,
                sumMs / frames);
            if (g_xrStats.n) {
                char line[400];
                g_xrStats.Format(line, sizeof(line));
                Log("xr: copia na thread XR (%ld quadros, media/max ms):%s", g_xrStats.n, line);
                g_xrStats = Stats{};
            }
            frames = shown = headShown = 0;
            sumMs = 0;
        }
    }
    g_sessRunning = false;
    EnterCriticalSection(&g_poseLock);
    g_headAt = 0;
    LeaveCriticalSection(&g_poseLock);
    Log("xr: thread OpenXR encerrada");
    return 0;
}

// ---------------------------------------------------------------- OpenXR
bool InitOpenXr() {
    uint32_t n = 0;
    if (!Ok(xrEnumerateInstanceExtensionProperties(nullptr, 0, &n, nullptr), "extensoes")) return false;
    std::vector<XrExtensionProperties> exts(n, {XR_TYPE_EXTENSION_PROPERTIES});
    xrEnumerateInstanceExtensionProperties(nullptr, n, &n, exts.data());
    bool d3d12 = false, rate = false, cylinder = false;
    for (const auto& e : exts) {
        d3d12 |= !strcmp(e.extensionName, XR_KHR_D3D12_ENABLE_EXTENSION_NAME);
        rate |= !strcmp(e.extensionName, XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
        cylinder |= !strcmp(e.extensionName, XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME);
    }
    if (!d3d12) {
        Log("xr: runtime sem XR_KHR_D3D12_enable");
        return false;
    }
    std::vector<const char*> enabled = {XR_KHR_D3D12_ENABLE_EXTENSION_NAME};
    if (rate) enabled.push_back(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
    if (cylinder) enabled.push_back(XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME);
    g_cylExt = cylinder;
    if (!cylinder) Log("xr: runtime sem XR_KHR_composition_layer_cylinder; painel plano");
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
    if (rate) {
        xrGetInstanceProcAddr(g_inst, "xrGetDisplayRefreshRateFB",
                              reinterpret_cast<PFN_xrVoidFunction*>(&g_getRate));
        xrGetInstanceProcAddr(g_inst, "xrEnumerateDisplayRefreshRatesFB",
                              reinterpret_cast<PFN_xrVoidFunction*>(&g_enumRates));
        xrGetInstanceProcAddr(g_inst, "xrRequestDisplayRefreshRateFB",
                              reinterpret_cast<PFN_xrVoidFunction*>(&g_reqRate));
    }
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
    g_actionsOk = InitActions();
    if (!g_actionsOk) Log("xr: sem controles Touch; segue so com a cabeca");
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

// ---------------------------------------------------------------- device D3D9 (thread do jogo)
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
    // Largura dobrada sempre: trocar entre painel e estereo nao recria o swapchain.
    HRESULT hr = g_owner->CreateTexture(back.Width * 2, back.Height, 1, D3DUSAGE_RENDERTARGET,
                                        D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &g_stage, nullptr);
    if (FAILED(hr)) return Fail("textura de estagio", hr);
    g_stage->GetSurfaceLevel(0, &g_stageSurf);
    Log("xr: estagio %ux%u (backbuffer fmt=%d msaa=%d)", back.Width * 2, back.Height, back.Format,
        back.MultiSampleType);
    return true;
}

// Textura nossa no formato do estagio, para o caminho separado.
bool EnsureInter(D3D12_RESOURCE_DESC d) {
    if (g_inter) {
        const D3D12_RESOURCE_DESC have = g_inter->GetDesc();
        if (have.Width == d.Width && have.Height == d.Height) return true;
        WaitFor(g_game, g_game.value);
    }
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    d.Alignment = 0;
    d.Flags = D3D12_RESOURCE_FLAG_NONE;
    d.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    ComPtr<ID3D12Resource> tex;
    HRESULT hr = g_dev->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON,
                                                nullptr, IID_PPV_ARGS(&tex));
    if (FAILED(hr)) return Fail("textura intermediaria", hr);
    EnterCriticalSection(&g_pubLock);
    g_inter = tex;
    LeaveCriticalSection(&g_pubLock);
    Log("xr: textura intermediaria %llux%u", d.Width, d.Height);
    return true;
}

// Copia o backbuffer para uma metade do estagio (criado na primeira vez).
bool StageHalf(int eye) {
    IDirect3DSurface9* back = nullptr;
    HRESULT hr = g_owner->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back);
    if (FAILED(hr)) return Fail("GetBackBuffer", hr);
    D3DSURFACE_DESC desc;
    back->GetDesc(&desc);
    if (!EnsureStage(desc)) {
        back->Release();
        return false;
    }
    const LONG w = static_cast<LONG>(desc.Width), x = eye ? w : 0;
    const RECT half{x, 0, x + w, static_cast<LONG>(desc.Height)};
    hr = g_testColor ? g_owner->ColorFill(g_stageSurf, &half, D3DCOLOR_XRGB(230, 120, 0))
                     : g_owner->StretchRect(back, nullptr, g_stageSurf, &half, D3DTEXF_NONE);
    back->Release();
    if (FAILED(hr)) return Fail(g_testColor ? "ColorFill" : "StretchRect", hr);
    return true;
}

// Diagnostico ([XR] DumpEyes=1): o estagio inteiro num BMP ao lado do .asi.
void Dump(const FrameTag& tag) {
    D3DSURFACE_DESC d;
    g_stageSurf->GetDesc(&d);
    IDirect3DSurface9* mem = nullptr;
    HRESULT hr = g_owner->CreateOffscreenPlainSurface(d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM, &mem,
                                                      nullptr);
    D3DLOCKED_RECT lock;
    if (SUCCEEDED(hr)) hr = g_owner->GetRenderTargetData(g_stageSurf, mem);
    if (SUCCEEDED(hr)) hr = mem->LockRect(&lock, nullptr, D3DLOCK_READONLY);
    if (FAILED(hr)) {
        Log("xr: dump falhou -> 0x%08lx", hr);
        if (mem) mem->Release();
        return;
    }
    static int n = 0;
    char path[MAX_PATH];
    snprintf(path, sizeof(path), "%sshvr-olhos-%d.bmp", g_dir, ++n);
    FILE* f = fopen(path, "wb");
    if (f) {
        BITMAPFILEHEADER fh{};
        BITMAPINFOHEADER ih{};
        ih.biSize = sizeof(ih);
        ih.biWidth = d.Width;
        ih.biHeight = -static_cast<LONG>(d.Height);  // de cima para baixo
        ih.biPlanes = 1;
        ih.biBitCount = 32;
        fh.bfType = 0x4D42;
        fh.bfOffBits = sizeof(fh) + sizeof(ih);
        fh.bfSize = fh.bfOffBits + d.Width * d.Height * 4;
        fwrite(&fh, sizeof(fh), 1, f);
        fwrite(&ih, sizeof(ih), 1, f);
        for (UINT y = 0; y < d.Height; ++y)
            fwrite(static_cast<const BYTE*>(lock.pBits) + y * lock.Pitch, 4, d.Width, f);
        fclose(f);
        Log("xr: dump %s (estereo=%d cabeca=%d)", path, tag.stereo, tag.head);
    }
    mem->UnlockRect();
    mem->Release();
}

// backbuffer -> estagio -> desembrulha -> copia (swapchain ou textura nossa) -> devolve ao D3D9On12
void Deliver(bool decouple, const FrameTag& tag) {
    Timer t;
    if (!StageHalf(tag.stereo ? 1 : 0)) return;
    HRESULT hr = S_OK;
    if (g_dumpEyes && g_dump.exchange(false)) Dump(tag);
    g_gameStats.Add(kStretch, t.Lap());
    if (g_mode == 1 && !g_roundtrip) return;  // diagnostico: 9On12 sem o nosso unwrap/return
    ComPtr<ID3D12Resource> res;
    hr = g_on12->UnwrapUnderlyingResource(g_stage, g_queue.Get(), IID_PPV_ARGS(&res));
    if (FAILED(hr)) {
        Fail("UnwrapUnderlyingResource", hr);
        return;
    }
    g_gameStats.Add(kUnwrap, t.Lap());
    const D3D12_RESOURCE_DESC rd = res->GetDesc();
    static bool logged = false;
    if (!logged) {
        logged = true;
        Log("xr: recurso desembrulhado %llux%u DXGI %d", rd.Width, rd.Height, rd.Format);
    }
    if (decouple) {
        if (EnsureInter(rd) && Begin(g_game)) {
            g_gameStats.Add(kFence, t.Lap());
            RecordCopy(g_game.cl.Get(), g_inter.Get(), res.Get(), D3D12_RESOURCE_STATE_COMMON);
            EnterCriticalSection(&g_pubLock);
            if (Submit(g_game)) {
                g_interTag = tag;
                ++g_serial;
            }
            LeaveCriticalSection(&g_pubLock);
            g_gameStats.Add(kSubmit, t.Lap());
        }
    } else if (g_mode == 2) {
        // acquire/release nao correm junto com o xrEndFrame da thread XR
        EnterCriticalSection(&g_lock);
        g_gameStats.Add(kLock, t.Lap());
        // como na 4.1: espera a copia do quadro anterior antes de gravar a proxima
        WaitFor(g_game, g_game.value);
        g_gameStats.Add(kFence, t.Lap());
        if (EnsureSwapchain(rd) && CopyToSwapchain(g_game, res.Get(), g_gameStats, t)) {
            g_chainTag = tag;
            g_imageReady = true;
        }
        LeaveCriticalSection(&g_lock);
    }
    t.Lap();
    // A fence diz ao 9On12 quando a fila terminou de ler o recurso.
    g_queue->Signal(g_game.fence.Get(), ++g_game.value);
    ID3D12Fence* fences[] = {g_game.fence.Get()};
    UINT64 values[] = {g_game.value};
    hr = g_on12->ReturnUnderlyingResource(g_stage, 1, values, fences);
    if (FAILED(hr)) Fail("ReturnUnderlyingResource", hr);
    g_gameStats.Add(kReturn, t.Lap());
}

}  // namespace

void Load(HMODULE self) {
    InitializeCriticalSection(&g_lock);
    InitializeCriticalSection(&g_pubLock);
    InitializeCriticalSection(&g_poseLock);
    InitializeCriticalSection(&g_subLock);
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
    g_curveKey = GetPrivateProfileIntA("XR", "CurveKey", VK_F7, path);
    g_pathKey = GetPrivateProfileIntA("XR", "PathKey", VK_F8, path);
    g_curved = GetPrivateProfileIntA("XR", "Curved", 1, path) != 0;
    g_decouple = GetPrivateProfileIntA("XR", "Decouple", 1, path) != 0;
    g_refresh = GetPrivateProfileIntA("XR", "RefreshRate", 72, path);
    g_roundtrip = GetPrivateProfileIntA("XR", "Roundtrip", 1, path);
    g_dumpEyes = GetPrivateProfileIntA("XR", "DumpEyes", 0, path);
    strcpy_s(g_ini, path);
    ReadSubtitleIni();
    g_pointerHz = GetPrivateProfileIntA("Controls", "PointerSmoothCentiHz", 100, path) / 100.0f;
    g_pointerBeta = GetPrivateProfileIntA("Controls", "PointerBeta", 4, path) * 1.0f;
    if (g_pointerHz < 0.05f) g_pointerHz = 0.05f;
    Log("xr: ponteiro filtrado: corte %.2f Hz parado, beta %.0f", g_pointerHz, g_pointerBeta);
    strcpy_s(g_dir, path);
    if (char* slash = strrchr(g_dir, '\\')) slash[1] = 0;
    Log("xr: Mode=%d TestColor=%d tela %.2f m a %.2f m Curved=%d Decouple=%d RefreshRate=%d Roundtrip=%d",
        g_mode, g_testColor, g_quadW, g_quadDist, g_curved.load(), g_decouple.load(), g_refresh,
        g_roundtrip);
    Log("xr: teclas recentrar=0x%x curva=0x%x caminho=0x%x", g_recenterKey, g_curveKey, g_pathKey);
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

void SetSubtitle(const wchar_t* text) {
    EnterCriticalSection(&g_subLock);
    const std::wstring t = text ? text : L"";
    if (t != g_subText) {
        g_subText = t;
        ++g_subSerial;
    }
    LeaveCriticalSection(&g_subLock);
}

bool SubtitleOk() { return g_subOn && !g_subFailed && g_sessRunning; }

bool GetHead(Head* out) {
    g_headWanted = true;
    EnterCriticalSection(&g_poseLock);
    *out = g_head;
    const ULONGLONG at = g_headAt;
    LeaveCriticalSection(&g_poseLock);
    return !g_headBroken && at && GetTickCount64() - at < 500;  // thread XR parada = sem cabeca
}

bool GetControls(Controls* out) {
    EnterCriticalSection(&g_poseLock);
    *out = g_controls;
    const ULONGLONG at = g_controlsAt;
    LeaveCriticalSection(&g_poseLock);
    return at && GetTickCount64() - at < 500;
}

bool Active(IDirect3DDevice9* dev) {
    if (!g_dev || g_failed || (g_mode == 2 && !g_sessRunning)) return false;
    return dev == g_owner || BindDevice(dev);
}

bool CaptureLeft(IDirect3DDevice9* dev) { return Active(dev) && StageHalf(0); }

void RequestDump() { g_dump = true; }

void OnPresent(IDirect3DDevice9* dev, const FrameTag& tag) {
    if (!Active(dev)) return;
    // as janelas de tempo nao misturam os dois caminhos
    static bool was = false;
    const bool decouple = g_decouple;
    if (decouple != was) {
        g_gameStats = Stats{};
        was = decouple;
    }
    Timer t;
    Deliver(decouple, tag);
    g_gameStats.Add(kTotal, t.Lap());
    if (++g_gameStats.n == 375) {  // ~5 s a 75 fps
        char line[400];
        g_gameStats.Format(line, sizeof(line));
        Log("xr: ponte %s (375 quadros, media/max ms):%s", decouple ? "separada" : "direta", line);
        g_gameStats = Stats{};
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
