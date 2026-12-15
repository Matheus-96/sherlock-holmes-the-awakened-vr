// xrprobe: sonda descartavel (#15), adaptada da sonda do coc-vr. Programa 32-bit que valida
// o runtime OpenXR com D3D11: cor diferente por olho + log da pose da cabeca.
// Uso: xrprobe.exe [segundos=20]   Log: xrprobe.log ao lado do exe.
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <cmath>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <vector>
#include <string>

static FILE* g_log;
static void Log(const char* fmt, ...) {
    char buf[1024];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    printf("%s\n", buf);
    if (g_log) { fprintf(g_log, "%s\n", buf); fflush(g_log); }
}
#define XR_CHECK(call) do { XrResult r_ = (call); if (XR_FAILED(r_)) { \
    char s_[XR_MAX_RESULT_STRING_SIZE] = "?"; xrResultToString(g_instance, r_, s_); \
    Log("FALHA %s -> %s (%d)", #call, s_, (int)r_); return 2; } } while (0)

static XrInstance g_instance = XR_NULL_HANDLE;

int main(int argc, char** argv) {
    int seconds = argc > 1 ? atoi(argv[1]) : 20;
    char path[MAX_PATH]; GetModuleFileNameA(nullptr, path, MAX_PATH);
    std::string logPath = path; logPath = logPath.substr(0, logPath.find_last_of("\\/") + 1) + "xrprobe.log";
    g_log = fopen(logPath.c_str(), "w");
    Log("xrprobe | processo de %d bits", (int)(sizeof(void*) * 8));

    // 1. extensoes disponiveis
    uint32_t extCount = 0;
    XrResult r = xrEnumerateInstanceExtensionProperties(nullptr, 0, &extCount, nullptr);
    if (XR_FAILED(r)) {
        Log("xrEnumerateInstanceExtensionProperties falhou (%d). Provavel: nenhum runtime OpenXR 32-bit registrado em HKLM\\SOFTWARE\\WOW6432Node\\Khronos\\OpenXR\\1.", (int)r);
        return 1;
    }
    std::vector<XrExtensionProperties> exts(extCount, {XR_TYPE_EXTENSION_PROPERTIES});
    xrEnumerateInstanceExtensionProperties(nullptr, extCount, &extCount, exts.data());
    bool hasD3D11 = false, hasRate = false;
    for (auto& e : exts) { Log("  ext: %s", e.extensionName); if (!strcmp(e.extensionName, XR_KHR_D3D11_ENABLE_EXTENSION_NAME)) hasD3D11 = true; if (!strcmp(e.extensionName, XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME)) hasRate = true; }
    if (!hasD3D11) { Log("Runtime sem XR_KHR_D3D11_enable."); return 1; }

    // 2. instancia
    std::vector<const char*> enabled = { XR_KHR_D3D11_ENABLE_EXTENSION_NAME };
    if (hasRate) enabled.push_back(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
    XrInstanceCreateInfo ici{XR_TYPE_INSTANCE_CREATE_INFO};
    strcpy(ici.applicationInfo.applicationName, "xrprobe");
    ici.applicationInfo.apiVersion = XR_API_VERSION_1_0;
    ici.enabledExtensionCount = (uint32_t)enabled.size(); ici.enabledExtensionNames = enabled.data();
    XR_CHECK(xrCreateInstance(&ici, &g_instance));
    XrInstanceProperties ip{XR_TYPE_INSTANCE_PROPERTIES};
    XR_CHECK(xrGetInstanceProperties(g_instance, &ip));
    Log("Runtime: %s (versao %u.%u.%u)", ip.runtimeName, XR_VERSION_MAJOR(ip.runtimeVersion), XR_VERSION_MINOR(ip.runtimeVersion), XR_VERSION_PATCH(ip.runtimeVersion));

    XrSystemGetInfo sgi{XR_TYPE_SYSTEM_GET_INFO}; sgi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XrSystemId sys;
    XR_CHECK(xrGetSystem(g_instance, &sgi, &sys));
    XrSystemProperties sp{XR_TYPE_SYSTEM_PROPERTIES};
    XR_CHECK(xrGetSystemProperties(g_instance, sys, &sp));
    Log("Sistema: %s | max swapchain %ux%u | tracking orient=%d pos=%d", sp.systemName,
        sp.graphicsProperties.maxSwapchainImageWidth, sp.graphicsProperties.maxSwapchainImageHeight,
        (int)sp.trackingProperties.orientationTracking, (int)sp.trackingProperties.positionTracking);

    // 3. D3D11 no adaptador que o runtime exige
    PFN_xrGetD3D11GraphicsRequirementsKHR getReq = nullptr;
    XR_CHECK(xrGetInstanceProcAddr(g_instance, "xrGetD3D11GraphicsRequirementsKHR", (PFN_xrVoidFunction*)&getReq));
    XrGraphicsRequirementsD3D11KHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
    XR_CHECK(getReq(g_instance, sys, &req));
    IDXGIFactory1* fac = nullptr; CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&fac);
    IDXGIAdapter1* adapter = nullptr;
    for (UINT i = 0; fac->EnumAdapters1(i, &adapter) == S_OK; ++i) {
        DXGI_ADAPTER_DESC1 d; adapter->GetDesc1(&d);
        if (d.AdapterLuid.LowPart == req.adapterLuid.LowPart && d.AdapterLuid.HighPart == req.adapterLuid.HighPart) { Log("Adaptador: %ls", d.Description); break; }
        adapter->Release(); adapter = nullptr;
    }
    if (!adapter) { Log("Adaptador exigido pelo runtime nao encontrado"); return 1; }
    ID3D11Device* dev = nullptr; ID3D11DeviceContext* ctx = nullptr;
    D3D_FEATURE_LEVEL fl = req.minFeatureLevel;
    HRESULT hr = D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, &fl, 1, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
    if (FAILED(hr)) { Log("D3D11CreateDevice falhou 0x%08lx", hr); return 1; }

    // 4. sessao
    XrGraphicsBindingD3D11KHR gb{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR}; gb.device = dev;
    XrSessionCreateInfo sci{XR_TYPE_SESSION_CREATE_INFO}; sci.next = &gb; sci.systemId = sys;
    XrSession session;
    XR_CHECK(xrCreateSession(g_instance, &sci, &session));
    if (hasRate) {  // so le: quem escolhe a taxa e o app do Virtual Desktop
        PFN_xrEnumerateDisplayRefreshRatesFB enumRates = nullptr; PFN_xrGetDisplayRefreshRateFB getRate = nullptr;
        xrGetInstanceProcAddr(g_instance, "xrEnumerateDisplayRefreshRatesFB", (PFN_xrVoidFunction*)&enumRates);
        xrGetInstanceProcAddr(g_instance, "xrGetDisplayRefreshRateFB", (PFN_xrVoidFunction*)&getRate);
        uint32_t n = 0; float cur = 0;
        if (enumRates && XR_SUCCEEDED(enumRates(session, 0, &n, nullptr)) && n) {
            std::vector<float> rates(n); enumRates(session, n, &n, rates.data());
            for (float hz : rates) Log("Taxa disponivel: %.0f Hz", hz);
        }
        if (getRate && XR_SUCCEEDED(getRate(session, &cur))) Log("Taxa atual: %.0f Hz", cur);
    }
    XrReferenceSpaceCreateInfo rsi{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    rsi.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL; rsi.poseInReferenceSpace.orientation.w = 1;
    XrSpace space; XR_CHECK(xrCreateReferenceSpace(session, &rsi, &space));
    rsi.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    XrSpace head; XR_CHECK(xrCreateReferenceSpace(session, &rsi, &head));

    uint32_t vcCount = 0; xrEnumerateViewConfigurationViews(g_instance, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &vcCount, nullptr);
    std::vector<XrViewConfigurationView> vcv(vcCount, {XR_TYPE_VIEW_CONFIGURATION_VIEW});
    XR_CHECK(xrEnumerateViewConfigurationViews(g_instance, sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, vcCount, &vcCount, vcv.data()));
    for (uint32_t i = 0; i < vcCount; ++i) Log("Olho %u: recomendado %ux%u", i, vcv[i].recommendedImageRectWidth, vcv[i].recommendedImageRectHeight);

    uint32_t fmtCount = 0; xrEnumerateSwapchainFormats(session, 0, &fmtCount, nullptr);
    std::vector<int64_t> fmts(fmtCount); xrEnumerateSwapchainFormats(session, fmtCount, &fmtCount, fmts.data());
    int64_t fmt = fmts[0];
    for (int64_t f : fmts) if (f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) { fmt = f; break; }
    Log("Formato do swapchain: %d", (int)fmt);

    struct Eye { XrSwapchain sc; std::vector<XrSwapchainImageD3D11KHR> imgs; uint32_t w, h; };
    std::vector<Eye> eyes(vcCount);
    for (uint32_t i = 0; i < vcCount; ++i) {
        XrSwapchainCreateInfo c{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        c.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT; c.format = fmt; c.sampleCount = 1;
        c.width = eyes[i].w = vcv[i].recommendedImageRectWidth; c.height = eyes[i].h = vcv[i].recommendedImageRectHeight;
        c.faceCount = 1; c.arraySize = 1; c.mipCount = 1;
        XR_CHECK(xrCreateSwapchain(session, &c, &eyes[i].sc));
        uint32_t n = 0; xrEnumerateSwapchainImages(eyes[i].sc, 0, &n, nullptr);
        eyes[i].imgs.assign(n, {XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
        xrEnumerateSwapchainImages(eyes[i].sc, n, &n, (XrSwapchainImageBaseHeader*)eyes[i].imgs.data());
    }

    // 5. laco de frames
    bool running = false, exiting = false;
    ULONGLONG t0 = GetTickCount64(); uint64_t frames = 0, shown = 0; int64_t lastLog = 0;
    double sumDt = 0; XrTime prevTime = 0;
    bool exitAsked = false;
    while (!exiting) {
        ULONGLONG elapsed = GetTickCount64() - t0;
        if (elapsed >= (ULONGLONG)seconds * 1000) {
            if (!running) break;
            if (!exitAsked) { exitAsked = true; Log("Tempo esgotado: xrRequestExitSession"); XR_CHECK(xrRequestExitSession(session)); }
            else if (elapsed >= (ULONGLONG)(seconds + 5) * 1000) { Log("Runtime nao encerrou a sessao em 5 s"); break; }
        }
        XrEventDataBuffer ev{XR_TYPE_EVENT_DATA_BUFFER};
        while (xrPollEvent(g_instance, &ev) == XR_SUCCESS) {
            if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
                auto* s = (XrEventDataSessionStateChanged*)&ev;
                Log("Estado da sessao: %d", (int)s->state);
                if (s->state == XR_SESSION_STATE_READY) {
                    XrSessionBeginInfo b{XR_TYPE_SESSION_BEGIN_INFO}; b.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                    XR_CHECK(xrBeginSession(session, &b)); running = true;
                } else if (s->state == XR_SESSION_STATE_STOPPING) { XrResult e_ = xrEndSession(session); Log("xrEndSession -> %d", (int)e_); running = false; }
                else if (s->state == XR_SESSION_STATE_EXITING || s->state == XR_SESSION_STATE_LOSS_PENDING) exiting = true;
            }
            ev = {XR_TYPE_EVENT_DATA_BUFFER};
        }
        if (!running) { Sleep(10); continue; }

        XrFrameState fs{XR_TYPE_FRAME_STATE}; XR_CHECK(xrWaitFrame(session, nullptr, &fs));
        XR_CHECK(xrBeginFrame(session, nullptr));
        std::vector<XrCompositionLayerProjectionView> pv(vcCount, {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW});
        XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
        bool submit = false;
        if (fs.shouldRender) {
            XrViewState vs{XR_TYPE_VIEW_STATE}; XrViewLocateInfo li{XR_TYPE_VIEW_LOCATE_INFO};
            li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO; li.displayTime = fs.predictedDisplayTime; li.space = space;
            std::vector<XrView> views(vcCount, {XR_TYPE_VIEW}); uint32_t vc = 0;
            XR_CHECK(xrLocateViews(session, &li, &vs, vcCount, &vc, views.data()));
            for (uint32_t i = 0; i < vcCount; ++i) {
                uint32_t idx; XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
                XR_CHECK(xrAcquireSwapchainImage(eyes[i].sc, &ai, &idx));
                XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO}; wi.timeout = XR_INFINITE_DURATION;
                XR_CHECK(xrWaitSwapchainImage(eyes[i].sc, &wi));
                ID3D11RenderTargetView* rtv = nullptr;
                D3D11_RENDER_TARGET_VIEW_DESC rd{}; rd.Format = (DXGI_FORMAT)fmt; rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
                dev->CreateRenderTargetView(eyes[i].imgs[idx].texture, &rd, &rtv);
                float col[4] = { i == 0 ? 0.8f : 0.05f, 0.1f, i == 0 ? 0.05f : 0.8f, 1 };  // olho esquerdo vermelho, direito azul
                ctx->ClearRenderTargetView(rtv, col); rtv->Release();
                XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO}; XR_CHECK(xrReleaseSwapchainImage(eyes[i].sc, &ri));
                pv[i].pose = views[i].pose; pv[i].fov = views[i].fov;
                pv[i].subImage.swapchain = eyes[i].sc; pv[i].subImage.imageRect = {{0, 0}, {(int)eyes[i].w, (int)eyes[i].h}};
            }
            ctx->Flush();
            layer.space = space; layer.viewCount = vcCount; layer.views = pv.data(); submit = true; ++shown;
            int64_t sec = (int64_t)((GetTickCount64() - t0) / 1000);
            if (sec != lastLog) { lastLog = sec;
                XrSpaceLocation hl{XR_TYPE_SPACE_LOCATION};
                XR_CHECK(xrLocateSpace(head, space, fs.predictedDisplayTime, &hl));
                const XrQuaternionf q = hl.pose.orientation; const XrVector3f p = hl.pose.position;
                const float deg = 57.29578f;
                float sp_ = 2 * (q.w * q.x - q.y * q.z); sp_ = sp_ > 1 ? 1 : sp_ < -1 ? -1 : sp_;
                Log("  cabeca pos(%.3f %.3f %.3f) m | yaw %.1f pitch %.1f roll %.1f graus | flags=0x%llx", p.x, p.y, p.z,
                    atan2f(2 * (q.w * q.y + q.x * q.z), 1 - 2 * (q.x * q.x + q.y * q.y)) * deg, asinf(sp_) * deg,
                    atan2f(2 * (q.w * q.z + q.x * q.y), 1 - 2 * (q.x * q.x + q.z * q.z)) * deg,
                    (unsigned long long)hl.locationFlags);
                Log("t=%llds frames=%llu | olho0 pos(%.3f %.3f %.3f) fov L%.1f R%.1f U%.1f D%.1f graus | flags=0x%llx", (long long)sec, (unsigned long long)frames,
                    views[0].pose.position.x, views[0].pose.position.y, views[0].pose.position.z,
                    views[0].fov.angleLeft * 57.29578f, views[0].fov.angleRight * 57.29578f, views[0].fov.angleUp * 57.29578f, views[0].fov.angleDown * 57.29578f,
                    (unsigned long long)vs.viewStateFlags);
            }
        }
        const XrCompositionLayerBaseHeader* layers[] = { (XrCompositionLayerBaseHeader*)&layer };
        XrFrameEndInfo fe{XR_TYPE_FRAME_END_INFO}; fe.displayTime = fs.predictedDisplayTime;
        fe.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE; fe.layerCount = submit ? 1 : 0; fe.layers = layers;
        XR_CHECK(xrEndFrame(session, &fe));
        if (prevTime) sumDt += (fs.predictedDisplayTime - prevTime) * 1e-9; prevTime = fs.predictedDisplayTime; ++frames;
    }
    Log("Fim: %llu frames (%llu renderizados), periodo medio previsto %.2f ms (%.1f Hz)", (unsigned long long)frames, (unsigned long long)shown,
        frames > 1 ? sumDt / (frames - 1) * 1000 : 0.0, frames > 1 ? (frames - 1) / sumDt : 0.0);
    for (auto& e : eyes) xrDestroySwapchain(e.sc);
    xrDestroySpace(head); xrDestroySpace(space);
    XrResult ds = xrDestroySession(session);
    ctx->Release(); dev->Release(); adapter->Release(); fac->Release();
    XrResult di = xrDestroyInstance(g_instance);
    Log("Encerramento: xrDestroySession -> %d | xrDestroyInstance -> %d", (int)ds, (int)di);
    fclose(g_log);
    return 0;
}
