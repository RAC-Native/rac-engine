// The Mods page's words and rows (menu.h).
#include <rac/mods/menu.h>

#include <rac/mods/library.h>

#include <cstddef>

namespace rac::mods {

namespace {
constexpr std::size_t kWords = static_cast<std::size_t>(Word::kCount);
constexpr const char* kTexts[5][kWords] = {
    {"Mods", "The mods in the mods folder, on or off", "On", "Off", "On at restart", "Off at restart", "Not loaded", "by", "version",
     "The change applies at the next start.", "Its mod.json could not be read.", "Mods on", "Needs setup", "Contains code.", "Sure? Cross: on",
     "This mod contains code: a program of its own that runs on your computer, with your rights. Turn it on only if you trust "
     "where it comes from. Cross again turns it on, anything else does not.",
     "It is for another game.", "Needs a game"},
    {"Mods", "Les mods du dossier mods, activés ou non", "Oui", "Non", "Oui au redémarrage", "Non au redémarrage", "Non chargé", "par", "version",
     "Le changement s'applique au prochain démarrage.", "Son mod.json est illisible.", "Mods actifs", "Setup requis", "Contient du code.",
     "Sûr ? Croix : oui",
     "Ce mod contient du code : un programme à lui qui s'exécute sur ton ordinateur, avec tes droits. Ne l'active que si tu fais "
     "confiance à sa provenance. Croix encore une fois l'active, toute autre touche non.",
     "Il est pour un autre jeu.", "Jeu requis"},
    {"Mods", "Die Mods im Ordner mods, an oder aus", "An", "Aus", "An nach Neustart", "Aus nach Neustart", "Nicht geladen", "von", "Version",
     "Die Änderung gilt ab dem nächsten Start.", "Seine mod.json ist nicht lesbar.", "Mods an", "Setup nötig", "Enthält Code.", "Sicher? Kreuz: an",
     "Diese Mod enthält Code: ein eigenes Programm, das auf deinem Computer mit deinen Rechten läuft. Schalte sie nur ein, "
     "wenn du ihrer Herkunft vertraust. Noch einmal Kreuz schaltet sie ein, alles andere nicht.",
     "Sie ist für ein anderes Spiel.", "Spiel fehlt"},
    {"Mods", "Los mods de la carpeta mods, sí o no", "Sí", "No", "Sí al reiniciar", "No al reiniciar", "No cargado", "de", "versión",
     "El cambio se aplica al próximo inicio.", "Su mod.json no se puede leer.", "Mods activos", "Falta el setup", "Contiene código.",
     "¿Seguro? Cruz: sí",
     "Este mod contiene código: un programa propio que se ejecuta en tu ordenador, con tus permisos. Actívalo solo si confías "
     "en su origen. Cruz otra vez lo activa, cualquier otra cosa no.",
     "Es para otro juego.", "Falta un juego"},
    {"Mod", "Le mod nella cartella mods, attive o no", "Sì", "No", "Sì al riavvio", "No al riavvio", "Non caricata", "di", "versione",
     "La modifica vale dal prossimo avvio.", "Il suo mod.json non si legge.", "Mod attive", "Serve il setup", "Contiene codice.", "Sicuro? Croce: sì",
     "Questa mod contiene codice: un programma suo che gira sul tuo computer, con i tuoi permessi. Attivala solo se ti fidi "
     "della sua provenienza. Croce di nuovo la attiva, altro no.",
     "È per un altro gioco.", "Serve un gioco"},
};
}  // namespace

Lang lang_of_game(int code) {
    switch (code) {
        case 2: return Lang::kFr;
        case 3: return Lang::kDe;
        case 4: return Lang::kEs;
        case 5: return Lang::kIt;
        default: return Lang::kEn;
    }
}

const char* word(Word w, Lang lang) { return kTexts[static_cast<std::size_t>(lang)][static_cast<std::size_t>(w)]; }

std::string ascii(std::string_view s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            out += s[i];
            continue;
        }
        std::size_t n = 1;
        while (i + n < s.size() && (static_cast<unsigned char>(s[i + n]) & 0xc0) == 0x80) ++n;
        // (U+00C0..U+00FF: 0xc3 and one byte; the letters after the upper-case ones 0x20 on)
        const unsigned second = n == 2 ? static_cast<unsigned char>(s[i + 1]) : 0;
        if (c == 0xc3) {
            static constexpr const char* kUpper[32] = {"A", "A", "A", "A", "Ae", "A", "AE", "C", "E", "E", "E", "E", "I", "I", "I", "I",
                                                       "?", "N", "O", "O", "O", "O", "Oe", "?", "O", "U", "U", "U", "Ue", "Y", "?", "ss"};
            static constexpr const char* kLower[32] = {"a", "a", "a", "a", "ae", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i",
                                                       "?", "n", "o", "o", "o", "o", "oe", "?", "o", "u", "u", "u", "ue", "y", "?", "y"};
            out += second < 0xa0 ? kUpper[second & 31] : kLower[second & 31];
        } else if (!(c == 0xc2 && (second == 0xa1 || second == 0xbf))) {  // (¡ ¿)
            out += '?';
        }
        i += n - 1;
    }
    return out;
}

int LibrarySource::count() const { return static_cast<int>(library_.list().size()); }
Item LibrarySource::item(int i) const {
    const Mod& m = library_.list()[static_cast<std::size_t>(i)];
    return {m.folder, m.name, m.author, m.version, m.description, m.error, m.wait, m.run_error, m.code, m.enabled, m.active, m.other_game, m.needs_game};
}
void LibrarySource::set_enabled(int i, bool on) { library_.set_enabled(static_cast<std::size_t>(i), on); }

RowState Menu::row_state(int i) const {
    if (!there(i)) return RowState::kNone;
    const Item m = source_.item(i);
    if (!m.error.empty()) return RowState::kBroken;
    if (i == state_.confirm) return RowState::kConfirm;
    if (m.enabled && !m.wait.empty()) return m.needs_game ? RowState::kNeedsGame : RowState::kSetup;
    if (m.active && !m.run_error.empty()) return RowState::kBroken;
    if (m.enabled != m.active) return m.enabled ? RowState::kOnNext : RowState::kOffNext;
    return m.enabled ? RowState::kOn : RowState::kOff;
}

std::string Menu::name(int i) const { return there(i) ? safe(source_.item(i).name) : std::string(); }

std::string Menu::value(int i, Lang lang) const {
    switch (row_state(i)) {
        case RowState::kNone: return "";
        case RowState::kOn: return word(Word::kOn, lang);
        case RowState::kOff: return word(Word::kOff, lang);
        case RowState::kOnNext: return word(Word::kOnNext, lang);
        case RowState::kOffNext: return word(Word::kOffNext, lang);
        case RowState::kSetup: return word(Word::kSetup, lang);
        case RowState::kBroken: return word(Word::kBroken, lang);
        case RowState::kNeedsGame: return word(Word::kNeedsGame, lang);
        case RowState::kConfirm: return word(Word::kConfirm, lang);
    }
    return "";
}

std::string Menu::help(int i, Lang lang) const {
    if (!there(i)) return "";
    const Item m = source_.item(i);
    // (the name, not the folder: it breaks between its words where a folder too long for a line is cut)
    const std::string name = safe(m.name.empty() ? m.folder : m.name);
    if (!m.error.empty()) return name + ": " + word(m.other_game ? Word::kOtherGame : Word::kBrokenHelp, lang);
    if (i == state_.confirm) return word(Word::kConfirmHelp, lang);
    if (m.enabled && !m.wait.empty()) return name + ": " + safe(m.wait);  // (the log's words)
    if (m.active && !m.run_error.empty()) return name + ": " + safe(m.run_error);
    std::string s = m.code ? word(Word::kCode, lang) : "";
    if (!m.description.empty()) s += (s.empty() ? "" : " ") + safe(m.description);
    std::string who;
    if (!m.author.empty()) who = std::string(word(Word::kBy, lang)) + " " + safe(m.author);
    if (!m.version.empty()) who += (who.empty() ? "" : ", ") + std::string(word(Word::kVersion, lang)) + " " + safe(m.version);
    if (!who.empty()) s += s.empty() ? who : " (" + who + ")";
    if (m.enabled != m.active && m.wait.empty()) s += (s.empty() ? "" : " ") + std::string(word(Word::kNextStart, lang));
    return s;
}

void Menu::step(int i) {
    if (!there(i)) return;
    const Item m = source_.item(i);
    if (m.code && !m.enabled && state_.confirm != i) {
        state_.confirm = i;
        return;
    }
    state_.confirm = -1;
    source_.set_enabled(i, !m.enabled);
}

bool Menu::scroll(bool up, bool down, int selected) {
    if (up || down) state_.confirm = -1;
    bool moved = false;
    // (the game's list stops at its ends: a press there with the row where it was is one past them)
    if (down && state_.last == rows_ - 1 && selected == rows_ - 1 && state_.top + rows_ < source_.count()) {
        ++state_.top;
        moved = true;
    } else if (up && state_.last == 0 && selected == 0 && state_.top > 0) {
        --state_.top;
        moved = true;
    }
    state_.last = selected;
    return moved;
}

std::string notice(std::size_t active, Lang lang) { return std::string(word(Word::kNotice, lang)) + ": " + std::to_string(active); }

}  // namespace rac::mods
