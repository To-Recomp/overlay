// SPDX-License-Identifier: MIT
// Every string the overlay itself writes (the manifest's texts come from the manifest, with its `l10n` translations).
// Two languages, English and French; the overlay's language is a setting of the player (`overlay/language` in the main
// config, the `overlay_language` row of the Language page). To add a language: a column in strings.cpp, and its code in
// `languages()`.
#pragma once

#include <string>
#include <vector>

namespace torecomp::overlay::str {

#define TOREC_STRINGS(X)                                                                                                    \
    X(title, "Settings", "Paramètres")                                                                                      \
    X(group_display, "Display", "Affichage")                                                                                \
    X(group_controls, "Controls", "Commandes")                                                                              \
    X(group_data, "Data", "Données")                                                                                        \
    X(group_extras, "Extras", "Extras")                                                                                     \
    X(page_video, "Video", "Vidéo")                                                                                         \
    X(page_speed, "Speed", "Vitesse")                                                                                       \
    X(page_capture, "Capture", "Capture")                                                                                   \
    X(page_audio, "Audio", "Audio")                                                                                         \
    X(page_controls, "Controls", "Commandes")                                                                               \
    X(page_language, "Language", "Langue")                                                                                  \
    X(page_memory_card, "Memory card", "Carte mémoire")                                                                     \
    X(page_quick_saves, "Quick saves", "Sauvegardes rapides")                                                               \
    X(page_mods, "Mods", "Mods")                                                                                            \
    X(page_cheats, "Cheats", "Cheats")                                                                                      \
    X(page_game, "Game", "Jeu")                                                                                             \
    X(page_help, "Help", "Aide")                                                                                            \
    X(restart, "Restart", "Redémarrer")                                                                                     \
    X(quit, "Quit", "Quitter")                                                                                              \
    X(close_hint, "%s / Esc: close", "%s / Échap : fermer")                                                                 \
    X(cancel, "Cancel", "Annuler")                                                                                          \
    X(restart_title, "Restart the game?", "Redémarrer la partie ?")                                                         \
    X(restart_body, "Progress that was not saved will be lost.", "La progression non sauvegardée sera perdue.")             \
    X(quit_title, "Quit the game?", "Quitter le jeu ?")                                                                     \
    X(quit_body, "Progress that was not saved will be lost. Your settings are already saved.",                              \
      "La progression non sauvegardée sera perdue. Vos réglages sont déjà enregistrés.")                                    \
    X(on, "On", "Activé")                                                                                                   \
    X(off, "Off", "Désactivé")                                                                                              \
    X(unavailable, " (unavailable)", " (indisponible)")                                                                     \
    X(none_bound, "None", "Aucune")                                                                                         \
    X(bound_to, "Bound to: %s", "Lié à : %s")                                                                               \
    X(edit, "Edit", "Modifier")                                                                                             \
    X(add, "Add", "Ajouter")                                                                                                \
    X(clear, "Clear", "Effacer")                                                                                            \
    X(restore, "Restore", "Restaurer")                                                                                      \
    X(restore_defaults, "Restore the defaults", "Restaurer les valeurs par défaut")                                     \
    X(click_again, "Click again", "Cliquer à nouveau")                                                                      \
    X(press_key, "Press a key...", "Appuyez sur une touche...")                                                             \
    X(press_pad, "Press a button or move a stick...", "Appuyez sur un bouton ou bougez un stick...")                        \
    X(press_pad_short, "Press...", "Appuyez...")                                                                            \
    X(press_hint, "Esc cancels; it also gives up after 5 seconds.", "Échap annule ; l'attente s'arrête aussi après 5 s.")   \
    X(no_host, "This program cannot read keys and buttons for rebinding.",                                                  \
      "Ce programme ne peut pas lire les touches et boutons pour les réassigner.")                                          \
    X(save_failed, "The change could not be saved.", "Le changement n'a pas pu être enregistré.")                           \
    X(nothing_here, "Nothing to configure on this page.", "Rien à régler sur cette page.")                                   \
    X(keys_section, "Keys and navigation", "Touches et navigation")                                                         \
    X(help_open, "%s, the Guide button (or Back + Start) opens and closes this menu.",                                      \
      "%s, le bouton Guide (ou Retour + Start) ouvre et ferme ce menu.")                                                    \
    X(help_nav, "LB/RB or PgUp/PgDn: page. Up/Down: rows. Left/Right: change. A: confirm. B: close.",                       \
      "LB/RB ou PgUp/PgDn : page. Haut/Bas : lignes. Gauche/Droite : modifier. A : valider. B : fermer.")                   \
    X(files_section, "Where the settings are", "Où sont les réglages")                                                      \
    X(files_note, "Settings are saved as soon as you change them. The launcher edits the same files.",                      \
      "Les réglages sont enregistrés dès que vous les changez. Le lanceur modifie les mêmes fichiers.")                     \
    X(no_files, "No configuration file is declared: nothing is saved.",                                                     \
      "Aucun fichier de configuration n'est déclaré : rien n'est enregistré.")                                              \
    X(fps_fmt, "%.0f FPS", "%.0f i/s")                                                                                      \
    X(fps_unit, "fps", "i/s")                                                                                               \
    X(bindings_hint, "Click a button, then press the new input (Esc cancels). Right-click a button to clear it.", "Cliquez sur un bouton, puis appuyez sur la nouvelle entrée (Échap annule). Clic droit sur un bouton pour l'effacer.") \
    X(stats_render, "Render", "Rendu")                                                                                      \
    X(stats_low1, "1% low", "1 % bas")                                                                                      \
    X(stats_low01, "0.1% low", "0,1 % bas")                                                                                 \
    X(stats_longest, "Longest", "Plus long")                                                                                \
    X(states_section, "Save states", "États de sauvegarde")                                                                 \
    X(save_state, "Save state", "Sauvegarder l'état")                                                                       \
    X(load_state, "Load state", "Charger l'état")                                                                           \
    X(save_state_help, "Slot %d: %s. Does not touch the game's own save.", "Emplacement %d : %s. Ne touche pas la sauvegarde du jeu.") \
    X(load_state_help, "Slot %d: %s.", "Emplacement %d : %s.")                                                              \
    X(slot_empty, "empty", "vide")                                                                                          \
    X(do_save, "Save", "Sauvegarder")                                                                                       \
    X(do_load, "Load", "Charger")                                                                                           \
    X(state_failed, "The state action failed.", "L'action sur l'état a échoué.")

enum class Id {
#define X(name, en, fr) name,
    TOREC_STRINGS(X)
#undef X
    count
};

// The text of `id` in the current language.
const char* tr(Id id);

// "en" or "fr"; anything else is English.
void set_language(const std::string& code);
const std::string& language();
const std::vector<std::string>& languages();

}  // namespace torecomp::overlay::str
