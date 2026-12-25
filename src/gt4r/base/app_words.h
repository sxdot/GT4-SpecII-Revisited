#pragma once
// The app's own words on the game's pages, in the languages the disc's menus have; English in any other.

#include <string_view>

namespace gt4r {

struct AppWords {
    const char* leaderboards; // the title's row
    const char* leaderboard;  // the place on Gran Turismo mode's map
    const char* leaderboard_help;
    const char* resume_race;
    const char* suspend_exit; // the pause menu's row
};

constexpr AppWords app_words(std::string_view language) {
    // (The square before the help is the disc's own in these four languages.)
    if (language == "ES")
        return {"Clasificación", "Clasificación", "■ Clasificación: consulta las vueltas más rápidas registradas en línea en cada circuito.",
                "Reanudar carrera", "Suspender y salir"};
    if (language == "FR")
        return {"Classements", "Classements", "■Classements : consultez les tours les plus rapides enregistrés en ligne sur chaque circuit.",
                "Reprendre la course", "Suspendre et quitter"};
    if (language == "IT")
        return {"Classifiche", "Classifiche", "■ Classifiche: guarda i giri più veloci registrati online su ogni circuito.", "Riprendi gara",
                "Sospendi ed esci"};
    if (language == "DE")
        return {"Bestenlisten", "Bestenlisten", "■Bestenlisten: Sehen Sie sich die schnellsten online gefahrenen Runden auf jeder Strecke an.",
                "Rennen fortsetzen", "Unterbrechen & Beenden"};
    return {"Leaderboards", "Leaderboard", "Leaderboard: See the fastest laps set online on every track.", "Resume Race", "Suspend & Exit"};
}

} // namespace gt4r
