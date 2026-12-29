// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.util.ArrayList;
import java.util.List;

/**
 * What Orbitals' companion knows without the game: its places in the order the story takes them, and the two players' tally of the minigames on their ship. The order is that of the game's own
 * numbering of its talks and level files (the game's note, "The companion"); the words are Alpine's own until the game's can be read. No Android classes: OrbitalsJvmTest
 */
final class OrbitalsStory {
    private OrbitalsStory() {}

    static final class Place {
        final String id, name, about;   // about: a line that gives nothing away
        Place(String id, String name, String about) { this.id = id; this.name = name; this.about = about; }
    }
    static final List<Place> PLACES = List.of(
            new Place("home", "Home station", "Where it starts"),
            new Place("ship", "Your ship", "One flies, the other looks after everything else"),
            new Place("asteroids", "Asteroid fields", "First flight out"),
            new Place("cannon", "Push cannon wreck", "A first wreck to get through"),
            new Place("merchant", "The merchant", "A stop on the way"),
            new Place("music", "Music wreck", "Keep the beat together"),
            new Place("colour", "Colour wreck", "Watch which colour is whose"),
            new Place("gravity", "Gravity wreck", "Up isn\u2019t always up"),
            new Place("pump", "Frozen depths", "Ice, pipes and pumps"),
            new Place("cargo", "Cargo ship", "Hold on tight"),
            new Place("graveyard", "Ship graveyard", "Wrecks as far as you can see"),
            new Place("trench", "Factory, the trench", "Mind the machines"),
            new Place("tower", "Factory, the tower", "All the way up"),
            new Place("gardens", "Secret gardens", "Greener than it should be"),
            new Place("last", "The last stretch", "Everything you\u2019ve learned"));

    static int at(String id) { for (int i = 0; i < PLACES.size(); i++) if (PLACES.get(i).id.equals(id)) return i; return 0; }

    static final int SCENES = 15;
    /** The number of a cutscene by its film ("BK2_Orbitals_S05_Animatics"): 1 to 15, 0 for any other */
    static int scene(String film) {
        int i = film == null ? -1 : film.indexOf("Orbitals_S");
        if (i < 0 || film.length() < i + 12) return 0;
        char a = film.charAt(i + 10), b = film.charAt(i + 11);
        if (a < '0' || a > '9' || b < '0' || b > '9') return 0;
        int n = (a - '0') * 10 + b - '0';
        return n <= SCENES ? n : 0;
    }

    // ---- The minigames' tally ----
    static final String[] GAME = {"Whack attack", "Capy catch", "Laser tag", "Laser tower", "Punching bag", "Reaction test", "Rhythm game", "Arcade cabinet"};
    static final String[] GAME_ID = {"whack", "capy", "lasertag", "lasertower", "punch", "react", "rhythm", "arcade"};
    /** A game of the list by what the running game calls it, -1 for one that is not in it */
    static int game(String s) { String k = s.toLowerCase(java.util.Locale.ROOT).replaceAll("[^a-z]", ""); for (int i = 0; i < GAME_ID.length; i++) if (k.contains(GAME_ID[i])) return i; return -1; }

    /** Who won what, in the order it happened: "m3" is Maki in game 3, "o3" Omura */
    static final class Tally {
        final List<String> wins = new ArrayList<>();
        static Tally of(String kept) {
            Tally t = new Tally();
            for (String w : (kept == null ? "" : kept).split(" ")) if (w.matches("[mo][0-9]") && w.charAt(1) - '0' < GAME.length) t.wins.add(w);
            return t;
        }
        String kept() { return String.join(" ", wins); }
        void win(boolean maki, int game) { wins.add((maki ? "m" : "o") + game); if (wins.size() > 2000) wins.remove(0); }
        boolean undo() { if (wins.isEmpty()) return false; wins.remove(wins.size() - 1); return true; }
        int of(boolean maki, int game) { int n = 0; for (String w : wins) if (w.equals((maki ? "m" : "o") + game)) n++; return n; }
        int all(boolean maki) { int n = 0; for (String w : wins) if (w.charAt(0) == (maki ? 'm' : 'o')) n++; return n; }
        /** "Maki leads by 2", "Even" */
        String says() { int d = all(true) - all(false); return wins.isEmpty() ? "No games yet" : d == 0 ? "All even" : (d > 0 ? "Maki" : "Omura") + " leads by " + Math.abs(d); }
    }
}
