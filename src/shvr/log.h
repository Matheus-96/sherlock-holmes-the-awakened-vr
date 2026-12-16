// Log do plugin (shvr.log), definido em shvr.cpp.
#pragma once
void Log(const char* fmt, ...);
// Cria e liga um hook MinHook, registrando o resultado.
bool Hook(const char* name, void* target, void* detour, void** original);
