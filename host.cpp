// Cargador mínimo: host.exe [multiplicador] [flowScale]. Enfoque el juego durante la cuenta atrás.
#include <windows.h>
#include <cstdio>
#include <cstdlib>

extern "C" __declspec(dllimport) HRESULT Init();
extern "C" __declspec(dllimport) void SetMultiplier(int);
extern "C" __declspec(dllimport) void SetFlowScale(float);
extern "C" __declspec(dllimport) void Shutdown();

int main(int argc, char** argv) {
    if (argc > 1) SetMultiplier(atoi(argv[1]));
    if (argc > 2) SetFlowScale((float)atof(argv[2]));
    for (int i = 5; i; i--) { printf("Enfoque el juego: %d\n", i); fflush(stdout); Sleep(1000); }
    HRESULT hr = Init();
    if (FAILED(hr)) { printf("Init fallo: 0x%08lx\n", (unsigned long)hr); return 1; }
    puts("En marcha. Enter en esta consola para salir.");
    getchar();
    Shutdown();
}
