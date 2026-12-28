// The message, in a process of its own (crash.cpp, start). Windows: a message box; macOS: osascript's; Linux: the desktop's own
// dialog program (kdialog, zenity), else xmessage. It offers to open the report's folder: the data folders are hidden ones.
#include "internal.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#else
#include <cerrno>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace rac::crash::detail {
namespace {

struct Words {
    const char* language;
    const char* stopped;  // (%: the game's title)
    const char* driver;   // (what follows it when the graphics driver stopped)
    const char* report;   // (then the path)
    const char* send;     // (then the address)
    const char* folder;   // the question
    const char* yes;
    const char* no;
};
// (UTF-8. The first is every other language's)
const Words kWords[] = {
    {"en", "% ran into a problem and had to close.\nYour saves are as you last left them.",
     "The graphics driver stopped working. If it happens again, update the graphics driver or lower the graphics options.",
     "What happened is written in this file:", "Nothing has been sent. If you want to help us fix it, send us the file here:",
     "Open the file's folder?", "Open the folder", "Close"},
    {"it", "% ha avuto un problema e si è dovuto chiudere.\nI tuoi salvataggi sono come li hai lasciati l'ultima volta.",
     "Il driver della scheda grafica ha smesso di funzionare. Se succede ancora, aggiorna il driver o abbassa le opzioni grafiche.",
     "Quello che è successo è scritto in questo file:", "Non è stato inviato nulla. Se vuoi aiutarci a sistemarlo, mandaci il file qui:",
     "Aprire la cartella del file?", "Apri la cartella", "Chiudi"},
    {"fr", "% a rencontré un problème et a dû se fermer.\nVos sauvegardes sont telles que vous les avez laissées.",
     "Le pilote de la carte graphique a cessé de fonctionner. Si cela se reproduit, mettez-le à jour ou baissez les options graphiques.",
     "Ce qui s'est passé est écrit dans ce fichier :", "Rien n'a été envoyé. Pour nous aider à corriger le problème, envoyez-nous le fichier ici :",
     "Ouvrir le dossier du fichier ?", "Ouvrir le dossier", "Fermer"},
    {"de", "% hat ein Problem festgestellt und musste beendet werden.\nDeine Spielstände sind so, wie du sie zuletzt gespeichert hast.",
     "Der Grafiktreiber funktioniert nicht mehr. Wenn es wieder passiert, aktualisiere ihn oder senke die Grafikoptionen.",
     "Was passiert ist, steht in dieser Datei:", "Es wurde nichts gesendet. Wenn du uns bei der Behebung helfen möchtest, schick uns die Datei hier:",
     "Den Ordner der Datei öffnen?", "Ordner öffnen", "Schließen"},
    {"es", "% ha tenido un problema y se ha cerrado.\nTus partidas guardadas están como las dejaste la última vez.",
     "El controlador de la tarjeta gráfica ha dejado de funcionar. Si vuelve a pasar, actualízalo o baja las opciones gráficas.",
     "Lo que ha pasado está escrito en este archivo:", "No se ha enviado nada. Si quieres ayudarnos a arreglarlo, envíanos el archivo aquí:",
     "¿Abrir la carpeta del archivo?", "Abrir la carpeta", "Cerrar"},
};
const Words& words(const std::string& language) {
    for (const Words& w : kWords)
        if (language == w.language) return w;
    return kWords[0];
}

#if defined(_WIN32)
std::wstring wide(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n > 0 ? n : 1), 0);
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    w.pop_back();
    return w;
}
#else
#if !defined(__APPLE__)
bool set(const char* name) {
    const char* v = std::getenv(name);
    return v != nullptr && *v != 0;
}
#endif

// A program of the PATH run to its end: its exit code, -1 when it is not there or was stopped
int run(std::initializer_list<std::string> args) {
    std::vector<char*> argv;
    for (const std::string& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    const pid_t p = fork();
    if (p < 0) return -1;
    if (p == 0) {
        execvp(argv[0], argv.data());
        _exit(127);
    }
    int status = 0;
    while (waitpid(p, &status, 0) < 0)
        if (errno != EINTR) return -1;
    return WIFEXITED(status) && WEXITSTATUS(status) != 127 ? WEXITSTATUS(status) : -1;
}
#endif

}  // namespace

std::string message_text(const std::string& language, const char* title, const std::string& path, const char* url, bool device_lost) {
    const Words& w = words(language);
    std::string s = w.stopped;
    s.replace(s.find('%'), 1, title);
    if (device_lost) s += std::string("\n\n") + w.driver;
    s += std::string("\n\n") + w.report + "\n" + path;
    if (url != nullptr && *url != 0) s += std::string("\n\n") + w.send + "\n" + url;
    return s;
}

bool message_possible() {
#if defined(_WIN32) || defined(__APPLE__)
    return true;
#else
    if (!set("DISPLAY") && !set("WAYLAND_DISPLAY")) return false;
    const char* path = std::getenv("PATH");
    std::string dirs = path != nullptr ? path : "/usr/bin:/bin";
    for (std::size_t at = 0; at <= dirs.size();) {
        const std::size_t end = std::min(dirs.find(':', at), dirs.size());
        for (const char* p : {"/zenity", "/kdialog", "/xmessage"})
            if (access((dirs.substr(at, end - at) + p).c_str(), X_OK) == 0) return true;
        at = end + 1;
    }
    return false;
#endif
}

void message_show(const char* title, const std::string& text, const std::filesystem::path& report, const std::string& language) {
    const Words& w = words(language);
#if defined(_WIN32)
    const std::wstring all = wide(text + "\n\n" + w.folder);
    // (OK and Cancel, not Yes and No: Windows turns off the X, Escape and Alt+F4 of a box that has no Cancel)
    if (MessageBoxW(nullptr, all.c_str(), wide(title).c_str(), MB_OKCANCEL | MB_ICONERROR | MB_SETFOREGROUND | MB_TOPMOST) != IDOK) return;
    const std::wstring args = L"/select,\"" + report.wstring() + L"\"";
    ShellExecuteW(nullptr, nullptr, L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
#elif defined(__APPLE__)
    // (the words as arguments, never inside the script; the last button is the default one)
    const int r = run({"osascript", "-e", "on run a", "-e",
                       "set b to button returned of (display alert (item 1 of a) message (item 2 of a) as critical buttons {item 3 of a, item 4 of a} default button 2)",
                       "-e", "if b is item 3 of a then error number 1", "-e", "end run", title, text, w.no, w.yes});
    if (r == 0) run({"open", "-R", report.string()});
#else
    if (!message_possible()) return;
    const char* desktop = std::getenv("XDG_CURRENT_DESKTOP");
    const bool kde = desktop != nullptr && std::strstr(desktop, "KDE") != nullptr;
    // (0: yes; 1: no, or the window closed; anything else: the program could not show it)
    int r = -1;
    for (const bool k : {kde, !kde}) {
        r = k ? run({"kdialog", "--title", title, "--yes-label", w.yes, "--no-label", w.no, "--warningyesno", text})
              : run({"zenity", "--question", "--no-markup", "--width=560", "--title", title, "--ok-label", w.yes, "--cancel-label", w.no, "--text", text});
        if (r == 0 || r == 1) break;
    }
    if (r == 0) run({"xdg-open", report.parent_path().string()});
    else if (r != 1) run({"xmessage", "-center", "-title", title, "-buttons", "OK:0", text});
#endif
}

}  // namespace rac::crash::detail
