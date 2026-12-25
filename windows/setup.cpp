// Instalador y desinstalador nativo Win32 autocontenido para freegeneration (Windows 10 1903+ / 11 x64).
// Instala en %LOCALAPPDATA%\freegeneration sin requerir privilegios de administrador.
// Uso:
//   freegeneration-setup-x64.exe          Instala con diálogo interactivo
//   freegeneration-setup-x64.exe /S       Instala en modo silencioso
//   freegeneration-setup-x64.exe /S /R    Lo mismo y abre el programa al terminar (así se actualiza desde su ventana)
//   freegeneration-setup-x64.exe /U [/S]  Desinstala (también automático si el ejecutable se llama desinstalar.exe)
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <objbase.h>
#include <cwctype>
#include <string>

static constexpr int RES_DLL = 101;
static constexpr int RES_HOST = 102;
static constexpr int RES_README = 103;
static constexpr int RES_GUI = 104;
static constexpr int RES_LIC_CUNNY = 105;
static constexpr int RES_LIC_GPL3 = 106;
#ifndef FG_VERSION // la pone build-installer.sh con la etiqueta de git
#define FG_VERSION L"0"
#endif
static constexpr wchar_t UNINST_KEY[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\freegeneration";

static bool extractResource(int id, const std::wstring& path) {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!r) return false;
    HGLOBAL g = LoadResource(nullptr, r);
    if (!g) return false;
    const void* data = LockResource(g);
    DWORD size = SizeofResource(nullptr, r);
    if (!data || !size) return false;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(f, data, size, &written, nullptr) && written == size;
    CloseHandle(f);
    return ok != FALSE;
}

static bool makeShortcut(const std::wstring& lnk, const std::wstring& target, const std::wstring& args, const std::wstring& workDir, const std::wstring& desc) {
    IShellLinkW* sl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl))) return false;
    sl->SetPath(target.c_str());
    if (!args.empty()) sl->SetArguments(args.c_str());
    if (!workDir.empty()) sl->SetWorkingDirectory(workDir.c_str());
    if (!desc.empty()) sl->SetDescription(desc.c_str());
    IPersistFile* pf = nullptr;
    bool ok = SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf)) && SUCCEEDED(pf->Save(lnk.c_str(), TRUE));
    if (pf) pf->Release();
    sl->Release();
    return ok;
}

static std::wstring knownDir(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &p)) && p) { r = p; CoTaskMemFree(p); }
    return r;
}

static void regStr(HKEY k, const wchar_t* name, const std::wstring& val) {
    RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)val.c_str(), (DWORD)((val.size() + 1) * sizeof(wchar_t)));
}
static void regDword(HKEY k, const wchar_t* name, DWORD val) {
    RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE*)&val, sizeof(val));
}

static std::wstring selfPath() {
    wchar_t buf[MAX_PATH * 2]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0]) - 1));
    return std::wstring(buf, n);
}

static bool hasArg(int argc, wchar_t** argv, wchar_t flag) {
    for (int i = 1; i < argc; i++) {
        if ((argv[i][0] == L'/' || argv[i][0] == L'-') && towupper(argv[i][1]) == towupper(flag) && argv[i][2] == 0) return true;
    }
    return false;
}

// Cierra el programa si está abierto: con él en marcha Windows no deja reemplazar ni borrar sus archivos.
static void closeRunningGui() {
    HWND w = FindWindowW(L"FreegenerationGuiWindow", nullptr);
    if (!w) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid);
    PostMessageW(w, WM_COMMAND, 1003 /* IDM_EXIT de gui.cpp; WM_CLOSE solo la esconde */, 0);
    if (p) { WaitForSingleObject(p, 5000); CloseHandle(p); }
}

static int doInstall(const std::wstring& dir, const std::wstring& menuDir, bool silent, bool reopen) {
    if (!silent) {
        std::wstring msg = L"¿Instalar freegeneration (x64) en:\n\n" + dir +
                           L"\n\nNo requiere permisos de administrador y puede desinstalarse desde Aplicaciones de Windows.";
        if (MessageBoxW(nullptr, msg.c_str(), L"Instalar freegeneration", MB_ICONQUESTION | MB_OKCANCEL) != IDOK) return 0;
    }
    closeRunningGui();
    CreateDirectoryW(dir.c_str(), nullptr);
    const std::wstring dll = dir + L"\\freegeneration.dll";
    const std::wstring host = dir + L"\\host.exe";
    const std::wstring gui = dir + L"\\freegeneration-gui.exe";
    const std::wstring readme = dir + L"\\README.md";
    const std::wstring licCunny = dir + L"\\LICENCIA-CuNNy.txt";
    const std::wstring licGpl3 = dir + L"\\LICENCIA-GPL3.txt";
    const std::wstring uninst = dir + L"\\desinstalar.exe";

    if (!extractResource(RES_DLL, dll) || !extractResource(RES_HOST, host) || !extractResource(RES_GUI, gui) ||
        !extractResource(RES_README, readme) || !extractResource(RES_LIC_CUNNY, licCunny) || !extractResource(RES_LIC_GPL3, licGpl3)) {
        if (!silent || reopen) MessageBoxW(nullptr, L"No se pudieron escribir los archivos.\nCierre freegeneration si está en marcha y vuelva a intentarlo.", L"Error de instalación", MB_ICONERROR);
        if (reopen) ShellExecuteW(nullptr, L"open", gui.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL);
        return 1;
    }
    const std::wstring me = selfPath();
    if (_wcsicmp(me.c_str(), uninst.c_str()) != 0) CopyFileW(me.c_str(), uninst.c_str(), FALSE);

    if (!menuDir.empty()) {
        CreateDirectoryW(menuDir.c_str(), nullptr);
        makeShortcut(menuDir + L"\\freegeneration.lnk", gui, L"", dir, L"Interfaz gráfica de freegeneration (atajo global Ctrl+Alt+S)");
        makeShortcut(menuDir + L"\\freegeneration consola (2x).lnk", host, L"2 0.5", dir, L"Generación de cuadros 2x por consola (5 s para enfocar el juego)");
        makeShortcut(menuDir + L"\\freegeneration consola (3x).lnk", host, L"3 0.5", dir, L"Generación de cuadros 3x por consola (5 s para enfocar el juego)");
        makeShortcut(menuDir + L"\\Desinstalar freegeneration.lnk", uninst, L"/U", dir, L"Desinstalar freegeneration");
    }

    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, UNINST_KEY, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
        regStr(k, L"DisplayName", L"freegeneration");
        regStr(k, L"DisplayVersion", FG_VERSION);
        regStr(k, L"Publisher", L"freegeneration");
        regStr(k, L"InstallLocation", dir);
        regStr(k, L"UninstallString", L"\"" + uninst + L"\" /U");
        regStr(k, L"QuietUninstallString", L"\"" + uninst + L"\" /U /S");
        regDword(k, L"NoModify", 1);
        regDword(k, L"NoRepair", 1);
        regDword(k, L"EstimatedSize", 1800);
        RegCloseKey(k);
    }

    if (reopen) ShellExecuteW(nullptr, L"open", gui.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL);
    if (!silent) {
        std::wstring done = L"freegeneration quedó instalado en:\n" + dir +
                            L"\n\nUso rápido:\n1. Ponga el juego en ventana sin bordes.\n2. Con el juego delante, pulse Ctrl+Alt+S para activar o desactivar.\n3. Insert abre el menú dentro del juego; lo que cambie se guarda para ese juego."
                            L"\n\n¿Abrir freegeneration ahora?";
        if (MessageBoxW(nullptr, done.c_str(), L"Instalación completa", MB_ICONINFORMATION | MB_YESNO) == IDYES)
            ShellExecuteW(nullptr, L"open", gui.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL);
    }
    return 0;
}

static int doUninstall(const std::wstring& dir, const std::wstring& menuDir, bool silent) {
    if (!silent) {
        if (MessageBoxW(nullptr, L"¿Desinstalar freegeneration de este usuario?", L"Desinstalar freegeneration", MB_ICONQUESTION | MB_YESNO) != IDYES) return 0;
    }
    closeRunningGui();
    if (!menuDir.empty()) {
        DeleteFileW((menuDir + L"\\freegeneration.lnk").c_str());
        DeleteFileW((menuDir + L"\\freegeneration consola (2x).lnk").c_str());
        DeleteFileW((menuDir + L"\\freegeneration consola (3x).lnk").c_str());
        DeleteFileW((menuDir + L"\\freegeneration (2x).lnk").c_str());
        DeleteFileW((menuDir + L"\\freegeneration (3x).lnk").c_str());
        DeleteFileW((menuDir + L"\\Desinstalar freegeneration.lnk").c_str());
        RemoveDirectoryW(menuDir.c_str());
    }
    RegDeleteKeyW(HKEY_CURRENT_USER, UNINST_KEY);
    DeleteFileW((dir + L"\\freegeneration.dll").c_str());
    DeleteFileW((dir + L"\\host.exe").c_str());
    DeleteFileW((dir + L"\\freegeneration-gui.exe").c_str());
    DeleteFileW((dir + L"\\README.md").c_str());
    DeleteFileW((dir + L"\\actualizacion.exe").c_str());
    DeleteFileW((dir + L"\\LICENCIA-CuNNy.txt").c_str());
    DeleteFileW((dir + L"\\LICENCIA-GPL3.txt").c_str());

    const std::wstring uninst = dir + L"\\desinstalar.exe";
    const std::wstring me = selfPath();
    if (_wcsicmp(me.c_str(), uninst.c_str()) == 0) {
        // Si nos ejecutamos desde la carpeta instalada, programar borrado al cerrar el proceso.
        std::wstring cmd = L"cmd.exe /c ping -n 2 127.0.0.1 >nul & del /f /q \"" + uninst + L"\" & rmdir /q \"" + dir + L"\"";
        STARTUPINFOW si{}; si.cb = sizeof(si); si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
        }
    } else {
        DeleteFileW(uninst.c_str());
        RemoveDirectoryW(dir.c_str());
    }

    if (!silent) MessageBoxW(nullptr, L"freegeneration se ha desinstalado.", L"Desinstalación completa", MB_ICONINFORMATION);
    return 0;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    const bool silent = hasArg(argc, argv, L'S');
    const bool reopen = hasArg(argc, argv, L'R');
    const std::wstring me = selfPath();
    const size_t slash = me.find_last_of(L"\\/");
    const std::wstring base = slash == std::wstring::npos ? me : me.substr(slash + 1);
    const bool uninstall = hasArg(argc, argv, L'U') || _wcsicmp(base.c_str(), L"desinstalar.exe") == 0;
    if (argv) LocalFree(argv);

    const std::wstring local = knownDir(FOLDERID_LocalAppData);
    const std::wstring programs = knownDir(FOLDERID_Programs);
    if (local.empty()) {
        if (!silent) MessageBoxW(nullptr, L"No se pudo localizar %LOCALAPPDATA%.", L"Error", MB_ICONERROR);
        if (SUCCEEDED(co)) CoUninitialize();
        return 1;
    }
    const std::wstring dir = local + L"\\freegeneration";
    const std::wstring menuDir = programs.empty() ? L"" : programs + L"\\freegeneration";
    int code = uninstall ? doUninstall(dir, menuDir, silent) : doInstall(dir, menuDir, silent, reopen);
    if (SUCCEEDED(co)) CoUninitialize();
    return code;
}
