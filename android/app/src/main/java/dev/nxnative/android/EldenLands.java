// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * What ELDEN RING's companion knows of the Lands Between by itself: the road the story takes, the lands and the great foes in them, and the sums a player does on paper (runes for a level, stones for a weapon).
 * Facts and this app's own words, no text of the game; what the player has done is the companion's to keep. No Android in here (EldenLandsTest)
 */
final class EldenLands {
    /** A foe worth writing down. keeps: 'r' leaves a remembrance, 'g' a remembrance and a Great Rune, ' ' neither */
    static final class Foe { final String id, name, place; final char keeps; Foe(String id, String name, String place, char keeps) { this.id = id; this.name = name; this.place = place; this.keeps = keeps; } }
    /** A land: hint says where it lies without naming what waits there; from: the step of the road (Step.id) from which it can be reached, "" from the start */
    static final class Land { final String id, name, hint, from; final boolean shadow; final List<Foe> foes = new ArrayList<>(); Land(String id, String name, String hint, String from, boolean shadow) { this.id = id; this.name = name; this.hint = hint; this.from = from; this.shadow = shadow; } }
    /** A step of the road: hint points, says tells. land: where it is; foe: done when that foe is, or "" */
    static final class Step { final String id, land, foe, hint, says; final boolean shadow; Step(String id, String land, String foe, String hint, String says, boolean shadow) { this.id = id; this.land = land; this.foe = foe; this.hint = hint; this.says = says; this.shadow = shadow; } }

    static final Map<String, Land> LANDS = new LinkedHashMap<>();
    static final List<Step> ROAD = new ArrayList<>();
    private static final Map<String, Foe> FOES = new LinkedHashMap<>();
    private static void land(String id, String name, String hint, String from, boolean shadow, String... foes) {
        Land l = new Land(id, name, hint, from, shadow);
        for (String f : foes) { String[] p = f.split("\\|"); Foe x = new Foe(id + "." + p[0], p[1], p[2], p.length > 3 ? p[3].charAt(0) : ' '); l.foes.add(x); FOES.put(x.id, x); }
        LANDS.put(id, l);
    }
    private static void step(String id, String land, String foe, String hint, String says) { ROAD.add(new Step(id, land, foe, hint, says, LANDS.get(land).shadow)); }

    static {
        land("limgrave", "Limgrave", "Where you step out into the open", "", false,
                "sentinel|Tree Sentinel|On the road by the Church of Elleh", "agheel|Flying Dragon Agheel|The lake in the middle", "darriwil|Bloodhound Knight Darriwil|Forlorn Hound Evergaol", "crucible|Crucible Knight|Stormhill Evergaol",
                "guardian|Guardian Golem|Highroad Cave", "beastman|Beastman of Farum Azula|Groveside Cave", "troll|Stonedigger Troll|Limgrave Tunnels", "watchdog|Erdtree Burial Watchdog|Stormfoot Catacombs", "duelist|Grave Warden Duelist|Murkwater Catacombs", "assassin|Black Knife Assassin|Deathtouched Catacombs");
        land("weeping", "Weeping Peninsula", "South of Limgrave, over the bridge", "", false,
                "leonine|Leonine Misbegotten|Castle Morne", "zamor|Ancient Hero of Zamor|Weeping Evergaol", "avatar|Erdtree Avatar|The Minor Erdtree", "shade|Cemetery Shade|Tombsward Catacombs", "miranda|Miranda the Blighted Bloom|Tombsward Cave", "runebear|Runebear|Earthbore Cave", "scaly|Scaly Misbegotten|Morne Tunnel");
        land("stormveil", "Stormveil Castle", "The castle on the cliff above Limgrave", "", false,
                "margit|Margit, the Fell Omen|Before the castle gate", "godrick|Godrick the Grafted|The far end of the castle|g");
        land("liurnia", "Liurnia of the Lakes", "Behind the castle, or around it by the cliff path", "", false,
                "loretta|Royal Knight Loretta|Caria Manor", "smarag|Glintstone Dragon Smarag|In the water, west of the academy", "adula|Glintstone Dragon Adula|Moonlight Altar", "bols|Bols, Carian Knight|Cuckoo's Evergaol", "alecto|Alecto, Black Knife Ringleader|Ringleader's Evergaol", "makar|Magma Wyrm Makar|Ruin-Strewn Precipice");
        land("academy", "Academy of Raya Lucaria", "In the middle of the lake, behind a sealed gate", "", false,
                "redwolf|Red Wolf of Radagon|The debate parlor", "rennala|Rennala, Queen of the Full Moon|The grand library|g");
        land("caelid", "Caelid", "East of Limgrave, where everything is red", "", false,
                "radahn|Starscourge Radahn|The Wailing Dunes, behind Redmane Castle|g", "ekzykes|Decaying Ekzykes|On the highway into Caelid", "oneil|Commander O'Neil|Swamp of Aeonia", "greyoll|Elder Dragon Greyoll|Dragonbarrow", "blackblade|Black Blade Kindred|Before the Bestial Sanctum", "godskin|Godskin Apostle|Divine Tower of Caelid", "nox|Nox Swordstress and Nox Priest|Sellia, Town of Sorcery");
        land("siofra", "Siofra and Nokron", "Down the great lift in the Mistwood", "", false,
                "ancestor|Ancestor Spirit|Hallowhorn Grounds, by the river", "mimic|Mimic Tear|Nokron, Eternal City", "regal|Regal Ancestor Spirit|Hallowhorn Grounds, in Nokron|r", "gargoyles|Valiant Gargoyles|Siofra Aqueduct", "dragonkin|Dragonkin Soldier|Siofra River");
        land("ainsel", "Ainsel and Nokstella", "Down a well in the east of Liurnia, and further by another way", "academy", false,
                "nokstella|Dragonkin Soldier of Nokstella|Ainsel River", "astel|Astel, Naturalborn of the Void|Past the Lake of Rot|r");
        land("deeproot", "Deeproot Depths", "Below the capital, where the roots end", "lift", false,
                "champions|Fia's Champions|Prince of Death's Throne", "fortissax|Lichdragon Fortissax|In a dream, near the end of a companion's story|r");
        land("altus", "Altus Plateau", "Up the great lift north of the lakes", "lift", false,
                "sentinels|Tree Sentinels|Before the capital's outer gate", "fellomen|Fell Twins|On the way to the Divine Tower", "lansseax|Ancient Dragon Lansseax|The cliffs in the west", "elemer|Elemer of the Briar|The Shaded Castle", "godefroy|Godefroy the Grafted|Golden Lineage Evergaol", "draconic|Draconic Tree Sentinel|The capital's inner gate");
        land("volcano", "Mt. Gelmir and Volcano Manor", "The mountain in the west of the plateau", "lift", false,
                "noble|Godskin Noble|The temple below the manor", "rykard|Rykard, Lord of Blasphemy|Past everything the manor asks|g", "fallingstar|Full-Grown Fallingstar Beast|The crater near the top", "wyrm|Magma Wyrm|Fort Laiedd");
        land("leyndell", "Leyndell, Royal Capital", "Below the great tree; its gate asks for two Great Runes", "lift", false,
                "shade|Godfrey, First Elden Lord (golden shade)|The Erdtree Sanctuary", "morgott|Morgott, the Omen King|The Elden Throne|g", "mohgomen|Mohg, the Omen|Far below, in the shunning-grounds");
        land("mountaintops", "Mountaintops of the Giants", "Up the lift behind the throne", "crown", false,
                "niall|Commander Niall|Castle Sol", "firegiant|Fire Giant|Before the great forge|r", "borealis|Borealis the Freezing Fog|The frozen lake", "roundrock|Vyke, Knight of the Roundtable|Lord Contender's Evergaol");
        land("snowfield", "Consecrated Snowfield", "Another way for the lift, for who has both halves of a secret medallion", "crown", false,
                "astel2|Astel, Stars of Darkness|Yelough Anix Tunnel", "theodorix|Great Wyrm Theodorix|The frozen river");
        land("mohgwyn", "Mohgwyn Palace", "A blood-red place below the ground", "lift", false,
                "mohg|Mohg, Lord of Blood|The Dynasty Mausoleum|g");
        land("haligtree", "Miquella's Haligtree", "Past the town of riddles in the snowfield", "crown", false,
                "loretta2|Loretta, Knight of the Haligtree|The way down to Elphael", "malenia|Malenia, Blade of Miquella|The roots of the tree|g");
        land("farum", "Crumbling Farum Azula", "Where the fire takes you", "forge", false,
                "duo|Godskin Duo|The Dragon Temple", "placidusax|Dragonlord Placidusax|A place in the ruins where one can lie down|r", "maliketh|Maliketh, the Black Blade|The great bridge's end|r");
        land("ashen", "Leyndell, Ashen Capital", "The capital, afterwards", "death", false,
                "gideon|Sir Gideon Ofnir, the All-Knowing|The Erdtree Sanctuary", "hoarah|Godfrey, First Elden Lord|The Elden Throne|r", "beast|Radagon and the Elden Beast|Inside the tree|r");
        land("gravesite", "Gravesite Plain", "The first plain in the shadow", "arm", true,
                "blackgaol|Blackgaol Knight|Western Nameless Mausoleum", "ghostflame|Ghostflame Dragon|The lake in the plain", "dancinglion|Divine Beast Dancing Lion|Belurat, Tower Settlement|r", "demihuman|Demi-Human Swordmaster Onze|Belurat Gaol", "rellana|Rellana, Twin Moon Knight|Castle Ensis|r");
        land("scadu", "Scadu Altus and Shadow Keep", "Past the castle on the plain", "arm", true,
                "hippo|Golden Hippopotamus|Behind the keep's main gate", "messmer|Messmer the Impaler|The top of the storehouse|r", "gaius|Commander Gaius|The keep's back gate|r", "scadutree|Scadutree Avatar|The foot of the Scadutree|r", "ralva|Ralva the Great Red Bear|The woods in the north");
        land("cerulean", "Cerulean Coast and the Fissure", "Down to the south, past the plain's edge", "arm", true,
                "putrescent|Putrescent Knight|Stone Coffin Fissure|r", "dancer|Dancer of Ranah|Southern Nameless Mausoleum");
        land("abyss", "Abyssal Woods", "Far below the keep, where no horse goes", "arm", true,
                "midra|Midra, Lord of Frenzied Flame|Midra's Manse|r");
        land("jagged", "Jagged Peak", "The mountain of dragons in the southeast", "arm", true,
                "drake|Jagged Peak Drake|The foot of the mountain", "senessax|Ancient Dragon Senessax|Near the top", "bayle|Bayle the Dread|The top");
        land("fingers", "Finger Ruins", "Three great holes, and a cathedral of bells", "arm", true,
                "metyr|Metyr, Mother of Fingers|Below the Cathedral of Manus Metyr|r");
        land("rauh", "Ancient Ruins of Rauh", "The ruins high above the plain", "arm", true,
                "romina|Romina, Saint of the Bud|The Church of the Bud|r", "rugalea|Rugalea the Great Red Bear|The ruins' east side");
        land("enirilim", "Enir-Ilim", "The tower behind the tower", "arm", true,
                "consort|Promised Consort Radahn|The gate of divinity|r");

        step("margit", "stormveil", "stormveil.margit", "The grace points to the castle on the cliff.", "Follow the road up Stormhill. A foe on the bridge guards the gate; it is fine to turn around first and come back stronger, the south and the caves give plenty.");
        step("godrick", "stormveil", "stormveil.godrick", "Someone sits on a throne at the far end of the castle.", "Two ways lead in: the main gate, or a hole in the wall on the left. Godrick the Grafted holds the first Great Rune.");
        step("academy", "academy", "academy.rennala", "A school of sorcery stands in the lake behind the castle.", "Its gate needs a glintstone key: one lies behind the dragon west of the academy. Rennala holds a Great Rune, and lets you spend your levels anew.");
        step("second", "caelid", "caelid.radahn", "The capital will ask for two Great Runes.", "Two of them open its gate, whichever they are. Starscourge Radahn in Caelid is another one to win, once the festival at Redmane Castle has begun.");
        step("lift", "altus", "", "The way up to the great tree is a lift, or a climb.", "The Grand Lift of Dectus takes both halves of its medallion: Fort Haight in Limgrave and Fort Faroth in Caelid. Without them, the ravine north of the lakes climbs up too.");
        step("crown", "leyndell", "leyndell.morgott", "The throne below the great tree is not empty.", "Through the capital, past the golden shade in the sanctuary, to Morgott, the Omen King. What the capital still has for you can wait, but not forever.");
        step("forge", "mountaintops", "mountaintops.firegiant", "There is a forge above the snow.", "Take the lift behind the throne to the mountains. The Fire Giant waits before the great forge.");
        step("death", "farum", "farum.maliketh", "Finish what you want in the capital first.", "Lighting the forge takes you to Farum Azula, and beating Maliketh there turns the capital to ash: whatever you left in it is out of reach afterwards.");
        step("throne", "ashen", "ashen.beast", "Back to where the road began to climb.", "Sir Gideon, then Godfrey, then the tree itself. Several endings are open by then; companions who still wait for you decide which.");
        step("arm", "mohgwyn", "mohgwyn.mohg", "A withered arm hangs out of a cocoon.", "The Land of Shadow opens once Starscourge Radahn and Mohg, Lord of Blood, are beaten: touch the arm in Mohgwyn Palace.");
        step("rellana", "gravesite", "gravesite.rellana", "A castle bars the way north of the plain.", "Rellana holds Castle Ensis. The tower settlement of Belurat, on the other side, can come first or later.");
        step("messmer", "scadu", "scadu.messmer", "The keep in the shadow has a master.", "Up through the specimen storehouse to Messmer. Look for Scadutree Fragments on the way: here they count for more than levels.");
        step("romina", "rauh", "rauh.romina", "Something is sealed, and the way there leads through a church.", "From the keep up into the Ruins of Rauh, to Romina. Behind her the sealing tree can be burnt.");
        step("gate", "enirilim", "enirilim.consort", "The tower is open now.", "Enir-Ilim begins at the top of Belurat.");
    }
    static Foe foe(String id) { return FOES.get(id); }
    /** The step the road is at: the first one that is not done, of the Lands Between or of the Land of Shadow; null at the road's end */
    static Step next(Set<String> done, boolean shadow) {
        for (Step s : ROAD) if ((s.shadow || s.id.equals("arm")) == shadow && !isDone(s, done)) return s;
        return null;
    }
    static boolean isDone(Step s, Set<String> done) { return done.contains("step." + s.id) || !s.foe.isEmpty() && done.contains(s.foe); }
    static boolean open(Land l, Set<String> done) {
        if (l.from.isEmpty()) return true;
        for (Foe f : l.foes) if (done.contains(f.id)) return true;   // (the player has been there, whatever the road says)
        for (Step s : ROAD) if (s.id.equals(l.from)) return isDone(s, done);
        return false;
    }
    static int count(Land l, Set<String> done) { int n = 0; for (Foe f : l.foes) if (done.contains(f.id)) n++; return n; }
    /** Great Runes won: Rennala's among them */
    static int greatRunes(Set<String> done) { int n = 0; for (Foe f : FOES.values()) if (f.keeps == 'g' && done.contains(f.id)) n++; return n; }

    // ---- sums
    static final int MOST = 713;
    /** The runes that take level l to l + 1 */
    static long levelCost(int l) { double x = Math.max(0, (l + 81 - 92) * 0.02); return (long) Math.floor((x + 0.1) * (l + 81.0) * (l + 81.0)) + 1; }
    static long cost(int from, int to) { long n = 0; for (int l = Math.max(1, from); l < Math.min(MOST, to); l++) n += levelCost(l); return n; }
    /** The highest level runes pay for from level l */
    static int reach(int l, long runes) { while (l < MOST && runes >= levelCost(l)) runes -= levelCost(l++); return l; }
    /** The smithing stones from one step of a weapon to another: stones[0..7] of each size, [8] the ancient dragon's. Ordinary weapons go to 25 (2, 4 and 6 of a size), somber ones to 10 (one of each of nine sizes) */
    static int[] stones(int from, int to, boolean somber) {
        int[] n = new int[somber ? 10 : 9];
        for (int s = from; s < Math.min(to, somber ? 10 : 25); s++) if (somber) n[s]++; else if (s == 24) n[8]++; else n[s / 3] += 2 * (s % 3 + 1);
        return n;
    }
    static List<Land> lands(boolean shadow) { List<Land> l = new ArrayList<>(); for (Land x : LANDS.values()) if (x.shadow == shadow) l.add(x); return Collections.unmodifiableList(l); }
    /** The game's own stamps, and what one put down here before had for a name */
    static final List<String> STAMPS = Arrays.asList("MENU_MAP_memo_20.png", "MENU_MAP_memo_21.png", "MENU_MAP_memo_22.png", "MENU_MAP_memo_23.png", "MENU_MAP_memo_24.png", "MENU_MAP_memo_25.png", "MENU_MAP_memo_26.png", "MENU_MAP_memo_27.png", "MENU_MAP_memo_28.png", "MENU_MAP_memo_29.png", "MENU_MAP_DropSoul.png");
    static final int[] MARK_STAMP = {8, 0, 5, 2, 7, 10};
    static final List<String> MARKS = Arrays.asList("A door I can't open", "Too strong for now", "Something out of reach", "Someone to talk to", "Not finished here", "My runes are here");

    // ---- the map: where a land's mark stands on the game's painting (squares of the world's grid, read off the painting), and which of its drawings it is
    static final class Pin { final String landId, realm, drawing; final float x, y; Pin(String landId, String realm, float x, float y, String drawing) { this.landId = landId; this.realm = realm; this.x = x; this.y = y; this.drawing = "MENU_MAP_" + drawing + ".png"; } }
    static final Map<String, Pin> PINS = new LinkedHashMap<>();
    /** A place of the world's grid (a square is 256 long) as a part of the painting's width, and of its height from above */
    static float across(float square) { return (square - 27.5f) / 45f; }
    static float down(float square) { return (64.5f - square) / 45f; }
    private static void pin(String id, String realm, float x, float y, String drawing) { PINS.put(id, new Pin(id, realm, across(x), down(y), drawing)); }
    static {
        pin("limgrave", "M00", 43.2f, 36.6f, "05");
        pin("weeping", "M00", 43.0f, 31.6f, "28");
        pin("stormveil", "M00", 39.3f, 38.9f, "50");
        pin("liurnia", "M00", 36.3f, 43.2f, "17");
        pin("academy", "M00", 34.7f, 45.3f, "52");
        pin("caelid", "M00", 48.0f, 38.5f, "18");
        pin("altus", "M00", 40.3f, 53.0f, "36");
        pin("volcano", "M00", 35.5f, 52.8f, "58");
        pin("leyndell", "M00", 44.9f, 51.3f, "60");
        pin("mountaintops", "M00", 51.0f, 57.3f, "29");
        pin("snowfield", "M00", 47.8f, 56.6f, "34");
        pin("haligtree", "M00", 49.0f, 61.0f, "55");
        pin("farum", "M00", 60.5f, 47.0f, "59");
        pin("ashen", "M00", 44.9f, 51.3f, "62");
        pin("siofra", "M01", 47.3f, 38.7f, "46");
        pin("ainsel", "M01", 37.3f, 47.5f, "46");
        pin("deeproot", "M01", 44.6f, 51.2f, "30");
        pin("mohgwyn", "M01", 50.2f, 38.0f, "47");
        pin("gravesite", "M10", 46.3f, 41.2f, "05");
        pin("scadu", "M10", 48.7f, 47.3f, "243");
        pin("cerulean", "M10", 47.5f, 39.0f, "217");
        pin("abyss", "M10", 50.2f, 40.2f, "241");
        pin("jagged", "M10", 54.2f, 39.6f, "249");
        pin("fingers", "M10", 50.3f, 45.3f, "248");
        pin("rauh", "M10", 45.5f, 47.3f, "247");
        pin("enirilim", "M10", 43.4f, 44.5f, "211");
    }
    /** The map fragments held, as the bits the painting's tiles are named by. The seas around come with the lands at them */
    static int fragments(String realm, Set<Integer> goods) {
        int n = 0;
        if (realm.equals("M01")) { for (int i = 0; i < 5; i++) if (goods.contains(8613 + i)) n |= 1 << i; return n; }
        if (realm.equals("M10")) { for (int i = 0; i < 5; i++) if (goods.contains(2008600 + i)) n |= 1 << i; return n; }
        for (int i = 0; i < 13; i++) if (goods.contains(8600 + i)) n |= 1 << i;
        if (goods.contains(8618)) n |= 1 << 13;
        int middle = 1 | 1 << 4 | 1 << 7 | 1 << 10; if ((n & middle) == middle) n |= 1 << 15;
        if ((n & 0x3fff) == 0x3fff) n |= 0x1f0000;
        return n;
    }
    static final int WHOLE = 0x1fffff;

    /** Great Runes with their SB_BigRunes sprite stems (dim _A / lit _B) */
    static final class RuneInfo { final String foeId, name, dim, lit; RuneInfo(String foeId, String name, String dim, String lit) { this.foeId = foeId; this.name = name; this.dim = dim; this.lit = lit; } }
    static final List<RuneInfo> GREAT_RUNES = Arrays.asList(
            new RuneInfo("stormveil.godrick", "Godrick", "MENU_BR_40052_A_Graft.png", "MENU_BR_40052_B_Graft.png"),
            new RuneInfo("caelid.radahn", "Radahn", "MENU_BR_40054_A_Radarn.png", "MENU_BR_40054_B_Radarn.png"),
            new RuneInfo("volcano.rykard", "Rykard", "MENU_BR_40053_A_Gool.png", "MENU_BR_40053_B_Gool.png"),
            new RuneInfo("leyndell.morgott", "Morgott", "MENU_BR_40051_A_Margit.png", "MENU_BR_40051_B_Margit.png"),
            new RuneInfo("mohgwyn.mohg", "Mohg", "MENU_BR_40055_A_Daemon.png", "MENU_BR_40055_B_Daemon.png"),
            new RuneInfo("haligtree.malenia", "Malenia", "MENU_BR_40056_A_Malenia.png", "MENU_BR_40056_B_Malenia.png")
    );

    /** Key item checklists (whetblades, bell bearings) */
    static final class CheckItem { final String id, name, where; CheckItem(String id, String name, String where) { this.id = id; this.name = name; this.where = where; } }
    static final List<CheckItem> WHETBLADES = Arrays.asList(
            new CheckItem("wb.iron", "Iron Whetblade", "Stormveil Castle (Stonesword Key room)"),
            new CheckItem("wb.glint", "Glintstone Whetblade", "Raya Lucaria Academy (Debate Parlor)"),
            new CheckItem("wb.redhot", "Red-Hot Whetblade", "Redmane Castle, Caelid"),
            new CheckItem("wb.sanct", "Sanctified Whetblade", "Leyndell, Fortified Manor"),
            new CheckItem("wb.black", "Black Whetblade", "Nokron, Night's Sacred Ground")
    );
    static final List<CheckItem> BELL_BEARINGS = Arrays.asList(
            new CheckItem("bb.smith1", "Smithing-Stone Miner's [1]", "Raya Lucaria Crystal Tunnel"),
            new CheckItem("bb.smith2", "Smithing-Stone Miner's [2]", "Sealed Tunnel, Altus Plateau"),
            new CheckItem("bb.smith3", "Smithing-Stone Miner's [3]", "Zamor Ruins, Mountaintops"),
            new CheckItem("bb.smith4", "Smithing-Stone Miner's [4]", "Godskin Duo, Farum Azula"),
            new CheckItem("bb.somber1", "Somberstone Miner's [1]", "Sellia Crystal Tunnel, Caelid"),
            new CheckItem("bb.somber2", "Somberstone Miner's [2]", "Altus Tunnel"),
            new CheckItem("bb.somber3", "Somberstone Miner's [3]", "First Church of Marika, Mountaintops"),
            new CheckItem("bb.somber4", "Somberstone Miner's [4]", "Tempest-Facing Balcony, Farum Azula"),
            new CheckItem("bb.somber5", "Somberstone Miner's [5]", "Beside the Great Bridge, Farum Azula"),
            new CheckItem("bb.glove1", "Glovewort Picker's [1]", "Wyndham Catacombs, Altus"),
            new CheckItem("bb.glove2", "Glovewort Picker's [2]", "Giants' Mountaintop Catacombs"),
            new CheckItem("bb.glove3", "Glovewort Picker's [3]", "Crumbling Farum Azula"),
            new CheckItem("bb.ghost1", "Ghost-Glovewort Picker's [1]", "Nokron, Eternal City"),
            new CheckItem("bb.ghost2", "Ghost-Glovewort Picker's [2]", "Nokstella, Eternal City"),
            new CheckItem("bb.ghost3", "Ghost-Glovewort Picker's [3]", "Elphael, Brace of the Haligtree")
    );

    /** Scadutree Blessing level (0..20) from total fragments held (max 50) */
    static int scaduLevel(int frags) {
        int[] need = {1, 2, 2, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3};
        int lv = 0, left = Math.max(0, frags);
        for (int n : need) { if (left < n) break; left -= n; lv++; }
        return lv;
    }
    /** Revered Spirit Ash Blessing level (0..10) from total ashes held (max 25) */
    static int reveredLevel(int ashes) {
        int[] need = {1, 1, 2, 2, 2, 2, 3, 3, 4, 5};
        int lv = 0, left = Math.max(0, ashes);
        for (int n : need) { if (left < n) break; left -= n; lv++; }
        return lv;
    }
}
