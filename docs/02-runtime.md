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

### No headset

Pendente.
