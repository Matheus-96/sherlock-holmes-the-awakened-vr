# 02 — Sonda XR e runtime (Fase 2)

Confiança: **observado** (medido nesta máquina) / **[hipótese]**.

## 2.1 Sonda XR descartável (#15)

`tools/xrprobe/`, adaptada da sonda do coc-vr. Exe 32-bit com D3D11: olho esquerdo vermelho, direito azul; loga a cada segundo a pose da cabeça (posição, yaw/pitch/roll), a pose do olho e o FOV; lê as taxas de atualização e encerra a sessão explicitamente.

```
scripts\build.bat
build\tools\xrprobe\xrprobe.exe 20     (segundos; log em build\tools\xrprobe\xrprobe.log)
```

### Sem headset conectado — observado (2026-12-15)

- Build x86 (MSVC Build Tools 18, OpenXR-SDK 1.1.65, loader estático) concluído.
- Runtime ativo 32-bit: **VirtualDesktopXR 1.1.0** (`HKLM\SOFTWARE\WOW6432Node\Khronos\OpenXR\1`).
- `xrGetSystem` devolve `XR_ERROR_FORM_FACTOR_UNAVAILABLE`: a sonda sai com código 2.

Extensões anunciadas pelo runtime 32-bit (observado):

`XR_KHR_D3D11_enable, XR_KHR_D3D12_enable, XR_KHR_vulkan_enable, XR_KHR_vulkan_enable2, XR_KHR_opengl_enable, XR_KHR_composition_layer_depth, XR_KHR_win32_convert_performance_counter_time, XR_KHR_convert_timespec_time, XR_EXT_win32_appcontainer_compatible, XR_KHR_visibility_mask, XR_FB_display_refresh_rate, XR_EXT_palm_pose, XR_EXT_active_action_set_priority, XR_OCULUS_audio_device_guid, XR_KHR_composition_layer_cylinder, XR_EXT_hand_tracking, XR_EXT_hand_tracking_data_source, XR_FB_hand_tracking_aim, XR_EXT_eye_gaze_interaction, XR_FB_eye_tracking_social, XR_FB_face_tracking, XR_FB_face_tracking2, XR_FB_body_tracking, XR_META_body_tracking_full_body, XR_META_body_tracking_fidelity, XR_META_body_tracking_calibration, XR_HTCX_vive_tracker_interaction, XR_MND_headless, XR_KHR_locate_spaces, XR_KHR_maintenance1, XR_EXT_local_floor, XR_EXT_uuid, XR_META_headset_id, XR_EXT_debug_utils`

Do escopo (`01-escopo.md`): `XR_KHR_composition_layer_cylinder` → painel curvo; `XR_KHR_D3D12_enable` → rota D3D9On12 (#20); `XR_FB_display_refresh_rate` → leitura da taxa (alvo 72 Hz).

### No headset — observado (2026-12-15, Quest 2 + Virtual Desktop, 30 s)

| Item | Valor |
|---|---|
| Sistema / GPU | Oculus Quest2 / AMD Radeon RX 9060 XT |
| Resolução recomendada por olho | 2112x2304 |
| Formato do swapchain | 29 (`DXGI_FORMAT_R8G8B8A8_UNORM_SRGB`) |
| FOV olho esquerdo (graus) | L-49 R45 U48 D-50 |
| Taxas anunciadas / atual | só 120 Hz / 120 Hz |
| Frames | 3551 (3542 renderizados), 118,3 Hz previstos |
| Pose da cabeça | yaw, pitch, roll e posição acompanharam o movimento; `flags=0xf` |

- Encerramento limpo: `xrEndSession`, `xrDestroySession` e `xrDestroyInstance` devolveram 0, código de saída 0 e o processo sumiu.
- O alvo do escopo é 72 Hz e a sessão veio a 120 Hz. [hipótese] A taxa segue o ajuste do app Virtual Desktop.
- Cores por olho: esquerdo vermelho, direito azul — [relato] do usuário (2026-12-15).

## 2.2 Escolha do runtime (#16)

**Decisão do usuário (2026-12-15): VDXR 32-bit** (VirtualDesktopXR, via Virtual Desktop).

- O jogo é x86 (`00-descoberta.md`, 0.1) e a sonda 2.1 rodou com esse runtime no Quest 2 — observado.
- Anuncia `XR_KHR_D3D12_enable` (rota D3D9On12, Fase 4) e `XR_KHR_composition_layer_cylinder` (painel curvo) — observado; o uso das duas ainda não foi testado.
- SteamVR (32-bit) e Meta Link ficam como alternativas não testadas.
- Pendência: a sessão da sonda veio a 120 Hz; o alvo é 72 Hz (`01-escopo.md`). Ajustar no Virtual Desktop e medir de novo na próxima sonda. [hipótese] A taxa segue o ajuste do app.
