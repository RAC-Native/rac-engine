// rac/control/menu.cpp — menu.h
#include "rac/control/menu.h"

#include <algorithm>
#include <cmath>

namespace rac::control {

namespace {
constexpr int kLangs = 5;


constexpr const char* kNames[static_cast<int>(Row::kCount)][kLangs] = {
    {"Control Style", "Style de controle", "Steuerungsstil", "Estilo de control", "Stile di controllo"},
    {"Aim View", "Vue de visee", "Zielansicht", "Vista de apuntado", "Visuale di mira"},
    {"Aim Distance", "Distance de visee", "Zieldistanz", "Distancia de apuntado", "Distanza di mira"},
    {"Aim Side Offset", "Decalage lateral", "Seitlicher Versatz", "Desplazamiento lateral", "Scarto laterale"},
    {"Aim Speed (Horizontal)", "Vitesse de visee (horiz.)", "Zielgeschw. (horizontal)", "Velocidad (horizontal)", "Velocita mira (orizz.)"},
    {"Aim Speed (Vertical)", "Vitesse de visee (vert.)", "Zielgeschw. (vertikal)", "Velocidad (vertical)", "Velocita mira (vert.)"},
    {"Trigger Fire", "Tir a la gachette", "Feuern mit Abzug", "Disparo con gatillo", "Fuoco col grilletto"},
    {"Aim in Fixed Cameras", "Viser en camera fixe", "Zielen bei fester Kamera", "Apuntar con camara fija", "Mira con camera fissa"},
    {"Movement", "Deplacement", "Bewegung", "Movimiento", "Movimento"},
    {"Vibration", "Vibration", "Vibration", "Vibracion", "Vibrazione"},
    {"Adaptive Triggers", "Gachettes adaptatives", "Adaptive Trigger", "Gatillos adaptativos", "Grilletti adattivi"},
    {"Aim Height", "Hauteur de visee", "Zielhoehe", "Altura de apuntado", "Altezza di mira"},
};
constexpr const char* kHelp[static_cast<int>(Row::kCount)][kLangs] = {
    {"How you move and aim. Modern: L2 aims, R2 fires, the right stick turns the aim.",
     "Comment se deplacer et viser. Moderne : L2 vise, R2 tire, le stick droit oriente la visee.",
     "Wie du dich bewegst und zielst. Modern: L2 zielt, R2 feuert, der rechte Stick dreht das Ziel.",
     "Como moverse y apuntar. Moderno: L2 apunta, R2 dispara, el stick derecho gira la mira.",
     "Come muoversi e mirare. Moderno: L2 mira, R2 spara, la levetta destra gira la mira."},
    {"While aiming: the view over the right shoulder, or centred behind the hero.",
     "En visant : la vue au-dessus de l'epaule droite, ou centree derriere le heros.",
     "Beim Zielen: die Ansicht uber der rechten Schulter oder mittig hinter dem Helden.",
     "Al apuntar: la vista sobre el hombro derecho, o centrada detras del heroe.",
     "Mentre miri: la visuale sopra la spalla destra, o centrata dietro l'eroe."},
    {"How far behind the hero the view is while aiming.", "La distance de la vue derriere le heros en visant.",
     "Wie weit die Ansicht beim Zielen hinter dem Helden ist.", "A que distancia detras del heroe esta la vista al apuntar.",
     "Quanto e lontana la visuale dietro l'eroe mentre miri."},
    {"How far to the right the view is while aiming.", "Le decalage de la vue vers la droite en visant.",
     "Wie weit rechts die Ansicht beim Zielen ist.", "Cuanto se desplaza la vista a la derecha al apuntar.",
     "Quanto e spostata a destra la visuale mentre miri."},
    {"How fast the right stick turns the aim left and right.", "Vitesse de la visee a gauche et a droite.",
     "Wie schnell der rechte Stick das Ziel seitlich dreht.", "Velocidad de la mira a izquierda y derecha.",
     "Quanto velocemente la levetta destra gira la mira a sinistra e destra."},
    {"How fast the right stick turns the aim up and down.", "Vitesse de la visee en haut et en bas.",
     "Wie schnell der rechte Stick das Ziel hoch und runter dreht.", "Velocidad de la mira arriba y abajo.",
     "Quanto velocemente la levetta destra gira la mira in alto e in basso."},
    {"R2 fires while aiming. Off: the game's own fire button only.", "R2 tire en visant. Non : le bouton de tir du jeu seulement.",
     "R2 feuert beim Zielen. Aus: nur die Feuertaste des Spiels.", "R2 dispara al apuntar. No: solo el boton de disparo del juego.",
     "R2 spara mentre miri. No: solo il tasto di fuoco del gioco."},
    {"Aim where the level fixes the camera too (the original does not allow it).",
     "Viser aussi la ou le niveau fixe la camera (l'original ne le permet pas).",
     "Auch zielen, wo das Level die Kamera festlegt (das Original erlaubt es nicht).",
     "Apuntar tambien donde el nivel fija la camara (el original no lo permite).",
     "Mira anche dove il livello fissa la telecamera (l'originale non lo permette)."},
    {"Original, Strafing (L2 / R2 strafe), or Responsive (Ratchet & Clank 3's running and jumps).",
     "Original, Pas de cote (L2 / R2), ou Reactif (la course et les sauts de Ratchet & Clank 3).",
     "Original, Seitwarts (L2 / R2), oder Direkt (Laufen und Springen aus Ratchet & Clank 3).",
     "Original, Lateral (L2 / R2), o Agil (la carrera y los saltos de Ratchet & Clank 3).",
     "Originale, Laterale (L2 / R2), o Reattivo (corsa e salti di Ratchet & Clank 3)."},
    {"The controller's vibration.", "La vibration de la manette.", "Die Vibration des Controllers.", "La vibracion del mando.",
     "La vibrazione del controller."},
    {"A DualSense's triggers resist while aiming and firing.", "Les gachettes d'une DualSense resistent en visant et en tirant.",
     "Die Trigger eines DualSense geben beim Zielen und Feuern Widerstand.",
     "Los gatillos de un DualSense ofrecen resistencia al apuntar y disparar.",
     "I grilletti di un DualSense fanno resistenza mentre miri e spari."},
    {"How high the view is while aiming, over the game's own height (0).",
     "La hauteur de la vue en visant, par rapport a celle du jeu (0).",
     "Wie hoch die Ansicht beim Zielen ist, gegenueber der des Spiels (0).",
     "A que altura esta la vista al apuntar, respecto a la del juego (0).",
     "Quanto e alta la visuale mentre miri, rispetto a quella del gioco (0)."},
};
constexpr const char* kStyles[4][kLangs] = {
    {"Third Person", "Troisieme personne", "Third-Person", "Tercera persona", "Terza persona"},
    {"Modern", "Moderne", "Modern", "Moderno", "Moderno"},
    {"Lock-Strafe", "Lock-Strafe", "Lock-Strafe", "Lock-Strafe", "Lock-Strafe"},
    {"First Person", "Premiere personne", "Ego-Perspektive", "Primera persona", "Prima persona"},
};
constexpr const char* kViews[2][kLangs] = {
    {"Shoulder", "Epaule", "Schulter", "Hombro", "Spalla"},
    {"Centred", "Centree", "Mittig", "Centrada", "Centrata"},
};
constexpr const char* kMoves[3][kLangs] = {
    {"Original", "Original", "Original", "Original", "Originale"},
    {"Strafing", "Pas de cote", "Seitwarts", "Lateral", "Laterale"},
    {"Responsive", "Reactif", "Direkt", "Agil", "Reattivo"},
};
constexpr const char* kVibes[3][kLangs] = {
    {"Off", "Non", "Aus", "No", "No"},
    {"Low", "Faible", "Schwach", "Baja", "Bassa"},
    {"High", "Forte", "Stark", "Alta", "Alta"},
};
constexpr const char* kOnOff[2][kLangs] = {
    {"Off", "Non", "Aus", "No", "No"},
    {"On", "Oui", "An", "Si", "Si"},
};

int li(Lang l) { return std::min(static_cast<int>(l), kLangs - 1); }
float stepf(float v, float lo, float hi, float st, int dir) {
    const int n = static_cast<int>(std::lround((hi - lo) / st));
    int i = static_cast<int>(std::lround((v - lo) / st)) + dir;
    if (i < 0) i = n;
    if (i > n) i = 0;
    return lo + static_cast<float>(i) * st;
}
}  // namespace

bool shown(Row r, const Settings& s, const GameRows& g) {
    const bool modern = s.style == Style::kModern;
    switch (r) {
        case Row::kStyle: return true;
        case Row::kAimView: case Row::kTriggerFire: case Row::kFixedCameraAim: return modern;
        case Row::kAimDistance: case Row::kAimSide: return modern && s.view == AimView::kShoulder;
        case Row::kAimSpeedH: case Row::kAimSpeedV: return modern && !g.own_speeds;
        case Row::kMovement: return g.movement;
        case Row::kVibration: return true;
        case Row::kAdaptiveTriggers: return g.dualsense && modern;
        case Row::kAimHeight: return modern;
        case Row::kCount: break;
    }
    return false;
}

Settings step(Row r, Settings s, int dir, const GameRows& g) {
    dir = dir < 0 ? -1 : 1;
    switch (r) {
        case Row::kStyle: {
            int v = static_cast<int>(s.style);
            for (int i = 0; i < 4; ++i) {
                v = (v + dir + 4) % 4;
                if (g.styles & (1u << v)) break;
            }
            s.style = static_cast<Style>(v);
            break;
        }
        case Row::kAimView: s.view = s.view == AimView::kShoulder ? AimView::kCentred : AimView::kShoulder; break;
        case Row::kAimDistance: s.aim_distance = stepf(s.aim_distance, 2.5f, 6.0f, 0.5f, dir); break;
        case Row::kAimSide: s.aim_side = stepf(s.aim_side, 0.0f, 1.2f, 0.15f, dir); break;
        case Row::kAimSpeedH: s.speed_h = static_cast<int>(stepf(static_cast<float>(s.speed_h), 25, 200, 25, dir)); break;
        case Row::kAimSpeedV: s.speed_v = static_cast<int>(stepf(static_cast<float>(s.speed_v), 25, 200, 25, dir)); break;
        case Row::kTriggerFire: s.trigger_fire = !s.trigger_fire; break;
        case Row::kFixedCameraAim: s.fixed_camera_aim = !s.fixed_camera_aim; break;
        case Row::kMovement: s.movement = static_cast<Movement>((static_cast<int>(s.movement) + dir + 3) % 3); break;
        case Row::kVibration: s.vibration = static_cast<Vibration>((static_cast<int>(s.vibration) + dir + 3) % 3); break;
        case Row::kAdaptiveTriggers: s.adaptive_triggers = !s.adaptive_triggers; break;
        case Row::kAimHeight: s.aim_height = stepf(s.aim_height, -0.5f, 1.5f, 0.1f, dir); break;
        case Row::kCount: break;
    }
    return clamped(s);
}

std::string row_name(Row r, Lang l) { return r < Row::kCount ? kNames[static_cast<int>(r)][li(l)] : ""; }
std::string row_help(Row r, Lang l) { return r < Row::kCount ? kHelp[static_cast<int>(r)][li(l)] : ""; }

std::string row_value(Row r, const Settings& s, Lang l) {
    const int L = li(l);
    switch (r) {
        case Row::kStyle: return kStyles[static_cast<int>(s.style) & 3][L];
        case Row::kAimView: return kViews[static_cast<int>(s.view) & 1][L];
        case Row::kAimDistance: return fixed_text(s.aim_distance, 1);
        case Row::kAimSide: return fixed_text(s.aim_side, 2);
        case Row::kAimSpeedH: return "x" + fixed_text(static_cast<float>(s.speed_h) / 100.0f, 2);  // (the games' fonts lack '%')
        case Row::kAimSpeedV: return "x" + fixed_text(static_cast<float>(s.speed_v) / 100.0f, 2);
        case Row::kTriggerFire: return kOnOff[s.trigger_fire][L];
        case Row::kFixedCameraAim: return kOnOff[s.fixed_camera_aim][L];
        case Row::kMovement: return kMoves[std::min(static_cast<int>(s.movement), 2)][L];
        case Row::kVibration: return kVibes[std::min(static_cast<int>(s.vibration), 2)][L];
        case Row::kAdaptiveTriggers: return kOnOff[s.adaptive_triggers][L];
        case Row::kAimHeight: return (s.aim_height > 0.04f ? "+" : "") + fixed_text(std::fabs(s.aim_height) < 0.05f ? 0.0f : s.aim_height, 1);
        case Row::kCount: break;
    }
    return "";
}

}  // namespace rac::control
