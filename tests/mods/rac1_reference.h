#pragma once
// rac1-native-game's Mods page as it was before it moved to rac::mods (src/game/enhance/mods_menu.cpp, dev 447ec65a): its words, a
// row's value, the help, the step and the window's moves, copied as they are over a list of made-up mods, for the comparison.
// One change since: the help begins with the mod's name, not its folder's (which the game cut when longer than a line).
#include <cstdint>
#include <string>
#include <vector>

namespace rac1_reference {

struct ModInfo {
    std::string folder, name, author, version, description, error, level_wait, code_wait, code_error;
    bool code = false, enabled = true, active = false;
};
inline std::vector<ModInfo> g_mods;
inline const std::vector<ModInfo>& mods_list() { return g_mods; }
inline void mods_set_enabled(size_t i, bool on) {
    if (i >= g_mods.size() || !g_mods[i].error.empty()) return;
    g_mods[i].enabled = on;
}
inline int g_top = 0, g_confirm = -1, g_prev_sel = 0, g_language = 0;
constexpr int VISIBLE = 10;

enum : int32_t { T_TITLE, T_OPTIONS_HELP, T_ON, T_OFF, T_ON_NEXT, T_OFF_NEXT, T_BROKEN, T_BY, T_VERSION, T_NEXT_START, T_BROKEN_HELP, T_NOTICE, T_SETUP, T_CODE, T_CONFIRM, T_CONFIRM_HELP, T_COUNT };
constexpr const char* TEXTS[4][T_COUNT] = {
    {"Mods", "The mods in the mods folder, on or off", "On", "Off", "On at restart", "Off at restart", "Not loaded", "by", "version",
     "The change applies at the next start.", "Its mod.json could not be read.", "Mods on", "Needs setup", "Contains code.", "Sure? Cross: on",
     "This mod contains code: a program of its own that runs on your computer, with your rights. Turn it on only if you trust "
     "where it comes from. Cross again turns it on, anything else does not."},
    {"Mods", "Die Mods im Ordner mods, an oder aus", "An", "Aus", "An nach Neustart", "Aus nach Neustart", "Nicht geladen", "von", "Version",
     "Die Aenderung gilt ab dem naechsten Start.", "Seine mod.json ist nicht lesbar.", "Mods an", "Setup noetig", "Enthaelt Code.", "Sicher? Kreuz: an",
     "Diese Mod enthaelt Code: ein eigenes Programm, das auf deinem Computer mit deinen Rechten laeuft. Schalte sie nur ein, "
     "wenn du ihrer Herkunft vertraust. Noch einmal Kreuz schaltet sie ein, alles andere nicht."},
    {"Mods", "Los mods de la carpeta mods, si o no", "Si", "No", "Si al reiniciar", "No al reiniciar", "No cargado", "de", "version",
     "El cambio se aplica al proximo inicio.", "Su mod.json no se puede leer.", "Mods activos", "Falta el setup", "Contiene codigo.", "Seguro? Cruz: si",
     "Este mod contiene codigo: un programa propio que se ejecuta en tu ordenador, con tus permisos. Activalo solo si confias "
     "en su origen. Cruz otra vez lo activa, cualquier otra cosa no."},
    {"Mod", "Le mod nella cartella mods, attive o no", "Si", "No", "Si al riavvio", "No al riavvio", "Non caricata", "di", "versione",
     "La modifica vale dal prossimo avvio.", "Il suo mod.json non si legge.", "Mod attive", "Serve il setup", "Contiene codice.", "Sicuro? Croce: si",
     "Questa mod contiene codice: un programma suo che gira sul tuo computer, con i tuoi permessi. Attivala solo se ti fidi "
     "della sua provenienza. Croce di nuovo la attiva, altro no."},
};

inline const char* const* texts() {
    switch (g_language) {
        case 3: return TEXTS[1];
        case 4: return TEXTS[2];
        case 5: return TEXTS[3];
        default: return TEXTS[0];
    }
}
inline std::string font_safe(const std::string& s) {
    std::string out;
    for (const char c : s) out += c >= 0x20 && c < 0x7f ? c : '?';
    return out;
}
inline int mod_count() { return static_cast<int>(mods_list().size()); }
inline std::string row_value(int i) {
    if (i < 0 || i >= mod_count()) return "";
    const ModInfo& m = mods_list()[static_cast<size_t>(i)];
    const char* const* t = texts();
    if (!m.error.empty()) return t[T_BROKEN];
    if (i == g_confirm) return t[T_CONFIRM];
    if (m.enabled && (!m.level_wait.empty() || !m.code_wait.empty())) return t[T_SETUP];  // (no usable build: its level or its code)
    if (m.active && !m.code_error.empty()) return t[T_BROKEN];  // (its code failed to load or start)
    if (m.enabled != m.active) return t[m.enabled ? T_ON_NEXT : T_OFF_NEXT];
    return t[m.enabled ? T_ON : T_OFF];
}

inline std::string help_text(int i) {
    if (i < 0 || i >= mod_count()) return "";
    const ModInfo& m = mods_list()[static_cast<size_t>(i)];
    const char* const* t = texts();
    if (!m.error.empty()) return font_safe(m.name) + ": " + t[T_BROKEN_HELP];
    if (i == g_confirm) return t[T_CONFIRM_HELP];
    if (m.enabled && !m.level_wait.empty()) return font_safe(m.name) + ": " + font_safe(m.level_wait);  // (the log's words)
    if (m.enabled && !m.code_wait.empty()) return font_safe(m.name) + ": " + font_safe(m.code_wait);
    if (m.active && !m.code_error.empty()) return font_safe(m.name) + ": " + font_safe(m.code_error);
    std::string s = m.code ? std::string(t[T_CODE]) : std::string();
    if (!m.description.empty()) s += (s.empty() ? "" : " ") + font_safe(m.description);
    std::string who;
    if (!m.author.empty()) who = std::string(t[T_BY]) + " " + font_safe(m.author);
    if (!m.version.empty()) who += (who.empty() ? "" : ", ") + std::string(t[T_VERSION]) + " " + font_safe(m.version);
    if (!who.empty()) s += (s.empty() ? "" : " (") + who + (s.empty() ? "" : ")");
    if (m.enabled != m.active && m.level_wait.empty() && m.code_wait.empty()) s += (s.empty() ? "" : " ") + std::string(t[T_NEXT_START]);
    return s;
}
inline void row_step(int i) {
    if (i < 0 || i >= mod_count()) return;
    const ModInfo& m = mods_list()[static_cast<size_t>(i)];
    if (m.code && !m.enabled && g_confirm != i) {  // (a mod with code: on only when confirmed, a second cross)
        g_confirm = i;
        return;
    }
    g_confirm = -1;
    mods_set_enabled(static_cast<size_t>(i), !m.enabled);
}
// mods_settings_dpad's window (the presses 0x1000 up, 0x4000 down); true when it moved
inline bool dpad(uint32_t pressed, int sel) {
    bool moved = false;
    if ((pressed & 0x5000u) != 0) g_confirm = -1;
    if ((pressed & 0x4000u) != 0 && g_prev_sel == VISIBLE - 1 && sel == VISIBLE - 1 && g_top + VISIBLE < mod_count()) {
        ++g_top;
        moved = true;
    } else if ((pressed & 0x1000u) != 0 && g_prev_sel == 0 && sel == 0 && g_top > 0) {
        --g_top;
        moved = true;
    }
    g_prev_sel = sel;
    return moved;
}

}  // namespace rac1_reference
