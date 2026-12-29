package dev.nxnative.android;

/**
 * Region catalog, songbook, and original Alpine Field Notes collectible guide for the optional dual-screen companion.
 * Covers 30 regions (20 overworld + 10 dungeons), 100 Gold Skulltulas, 36 Heart Pieces, key upgrades and the 10 Magic Bean soft-soil patches.
 */
final class CompanionData {
    static final int KIND_SKULLTULA = 0;
    static final int KIND_HEART = 1;
    static final int KIND_UPGRADE = 2;
    static final int KIND_BEAN = 3;

    static final int ERA_CHILD = 1;
    static final int ERA_ADULT = 2;
    static final int ERA_BOTH = 3;

    static final class Region {
        final String id;
        final String name;
        final String shortLabel;
        final float x; // normalized 0..1 on stylized world map
        final float y;
        final boolean dungeon;
        final int worldEra; // ERA_CHILD, ERA_ADULT, ERA_BOTH, or 0 (not shown on world map)
        final float mapSpan;
        final String romfsMapChild;
        final String romfsMapAdult;

        Region(String id, String name, String shortLabel, float x, float y, boolean dungeon,
               int worldEra, float mapSpan, String romfsMapChild, String romfsMapAdult) {
            this.id = id;
            this.name = name;
            this.shortLabel = shortLabel;
            this.x = x;
            this.y = y;
            this.dungeon = dungeon;
            this.worldEra = worldEra;
            this.mapSpan = mapSpan;
            this.romfsMapChild = romfsMapChild;
            this.romfsMapAdult = romfsMapAdult;
        }

        String romfsMap(boolean adult) {
            return adult ? (romfsMapAdult != null ? romfsMapAdult : romfsMapChild)
                         : (romfsMapChild != null ? romfsMapChild : romfsMapAdult);
        }
    }

    static final class Item {
        final String id;
        final String regionId;
        final int kind;
        final int era;
        final boolean nightOnly;
        final String title;
        final String clue; // Spoiler-light directional nudge (Suggested Hints mode)
        final String hint; // Concise original step-by-step field note (Full Guide mode)

        Item(String id, String regionId, int kind, int era, boolean nightOnly, String title, String clue, String hint) {
            this.id = id;
            this.regionId = regionId;
            this.kind = kind;
            this.era = era;
            this.nightOnly = nightOnly;
            this.title = title;
            this.clue = clue;
            this.hint = hint;
        }
    }

    private static final String F = "UI/CustomTex/Map/Field/";
    private static final String D = "UI/CustomTex/Map/Dungeon/";

    static final Region[] REGIONS = {
        new Region("kokiri",     "Kokiri Forest",         "Kokiri",     0.645f, 0.715f, false, ERA_BOTH,   280f, F+"KokiriForest_Child_00.bntx.zs",        F+"KokiriForest_Adult_00.bntx.zs"),
        new Region("lost_woods", "Lost Woods",            "Lost Woods", 0.745f, 0.680f, false, ERA_BOTH,   500f, F+"LostWood_Child_00.bntx.zs",            F+"LostWood_Adult_00.bntx.zs"),
        new Region("meadow",     "Sacred Grove",          "S. Grove",   0.845f, 0.715f, false, ERA_BOTH,   280f, F+"SacredForestMeadow_Child_00.bntx.zs",  F+"SacredForestMeadow_Adult_00.bntx.zs"),
        new Region("field",      "Hyrule Field",          "Hyrule Fld", 0.380f, 0.630f, false, ERA_BOTH,  1200f, F+"HyruleField_Child_00.bntx.zs",         F+"HyruleField_Adult_00.bntx.zs"),
        new Region("market",     "Hyrule Castle Town",    "Castle Twn", 0.405f, 0.435f, false, ERA_BOTH,   240f, F+"Market_Child_00.bntx.zs",              F+"Market_Adult_00.bntx.zs"),
        new Region("castle",     "Hyrule / Ganondorf's Castle", "Castle", 0.385f, 0.320f, false, ERA_BOTH, 440f, F+"HyruleCastle_Child_00.bntx.zs",        F+"GanonCastle_Adult_00.bntx.zs"),
        new Region("ranch",      "Lon Lon Ranch",         "Lon Lon",    0.345f, 0.515f, false, ERA_BOTH,   280f, F+"LonLonRanch_Child_00.bntx.zs",         F+"LonLonRanch_Adult_00.bntx.zs"),
        new Region("kakariko",   "Kakariko Village",      "Kakariko",   0.645f, 0.465f, false, ERA_BOTH,   300f, F+"KakarikoVillage_Child_00.bntx.zs",     F+"KakarikoVillage_Adult_00.bntx.zs"),
        new Region("graveyard",  "Graveyard",             "Graveyard",  0.805f, 0.395f, false, ERA_BOTH,   250f, F+"Graveyard_Child_00.bntx.zs",           F+"Graveyard_Adult_00.bntx.zs"),
        new Region("trail",      "Death Mountain Trail",  "DM Trail",   0.575f, 0.340f, false, ERA_BOTH,   480f, F+"DeathMountainTrail_Child_00.bntx.zs",  F+"DeathMountainTrail_Adult_00.bntx.zs"),
        new Region("goron",      "Goron City",            "Goron City", 0.695f, 0.285f, false, ERA_BOTH,   260f, F+"GoronCity_Child_00.bntx.zs",           F+"GoronCity_Adult_00.bntx.zs"),
        new Region("crater",     "Death Mountain Crater", "DM Crater",  0.655f, 0.045f, false, ERA_BOTH,   440f, F+"DeathMountainCrater_Child_00.bntx.zs", F+"DeathMountainCrater_Adult_00.bntx.zs"),
        new Region("river",      "Zora River",            "Zora River", 0.605f, 0.585f, false, ERA_BOTH,   580f, F+"ZoraRiver_Child_00.bntx.zs",           F+"ZoraRiver_Adult_00.bntx.zs"),
        new Region("domain",     "Zora Domain",           "Z. Domain",  0.745f, 0.580f, false, ERA_BOTH,   300f, F+"ZoraDomain_Child_00.bntx.zs",          F+"ZoraDomain_Adult_00.bntx.zs"),
        new Region("fountain",   "Zora Fountain",         "Z. Fount.",  0.855f, 0.545f, false, ERA_BOTH,   440f, F+"ZoraFountain_Child_00.bntx.zs",        F+"ZoraFountain_Adult_00.bntx.zs"),
        new Region("lake",       "Lake Hylia",            "Lake Hylia", 0.400f, 0.875f, false, ERA_BOTH,   700f, F+"LakeHylia_Child_00.bntx.zs",           F+"LakeHylia_Adult_00.bntx.zs"),
        new Region("valley",     "Gerudo Valley",         "G. Valley",  0.195f, 0.625f, false, ERA_BOTH,   500f, F+"GerudoValley_Child_00.bntx.zs",        F+"GerudoValley_Adult_00.bntx.zs"),
        new Region("fortress",   "Gerudo Fortress",       "Fortress",   0.130f, 0.485f, false, ERA_ADULT,  440f, F+"GerudoFortress_Adult_00.bntx.zs",      F+"GerudoFortress_Adult_00.bntx.zs"),
        new Region("wasteland",  "Mirage Desert",         "Mirage D.",  0.060f, 0.390f, false, ERA_BOTH,   780f, F+"HountedWasteland_Child_00.bntx.zs",    F+"HountedWasteland_Adult_00.bntx.zs"),
        new Region("colossus",   "Evil Desert Colossus",  "Colossus",   0.100f, 0.265f, false, ERA_BOTH,   540f, F+"DesertColossus_Child_00.bntx.zs",      F+"DesertColossus_Adult_00.bntx.zs"),
        new Region("deku",       "Great Deku Tree",       "Deku Tree",  0.720f, 0.835f, true,  ERA_CHILD,  190f, D+"InsideTheDekuTree_All.bntx.zs",        D+"InsideTheDekuTree_All.bntx.zs"),
        new Region("dodongo",    "Dodongo Cavern",        "Dodongo",    0.545f, 0.185f, true,  ERA_BOTH,   260f, D+"DodongoCavern_All.bntx.zs",            D+"DodongoCavern_All.bntx.zs"),
        new Region("jabu",       "Lord Jabu-Jabu's Belly","Jabu-Jabu",  0.825f, 0.470f, true,  ERA_CHILD,  260f, D+"InsideJabuJabuBelly_All.bntx.zs",      D+"InsideJabuJabuBelly_All.bntx.zs"),
        new Region("forest",     "Forest Temple",         "Forest T.",  0.935f, 0.605f, true,  ERA_ADULT,  300f, D+"ForestTemple_All.bntx.zs",             D+"ForestTemple_All.bntx.zs"),
        new Region("fire",       "Fire Temple",           "Fire T.",    0.655f, 0.160f, true,  ERA_ADULT,  300f, D+"FireTemple_All.bntx.zs",               D+"FireTemple_All.bntx.zs"),
        new Region("ice",        "Ice Cavern",            "Ice Cav.",   0.945f, 0.415f, true,  ERA_ADULT,  200f, D+"IceCavern_All.bntx.zs",                D+"IceCavern_All.bntx.zs"),
        new Region("water",      "Water Temple",          "Water T.",   0.375f, 0.960f, true,  ERA_ADULT,  280f, D+"WaterTemple_All.bntx.zs",              D+"WaterTemple_All.bntx.zs"),
        new Region("well",       "Bottom of the Well",    "Well",       0.695f, 0.370f, true,  ERA_CHILD,  190f, D+"BottomOfTheWell_All.bntx.zs",          D+"BottomOfTheWell_All.bntx.zs"),
        new Region("shadow",     "Shadow Temple",         "Shadow T.",  0.855f, 0.295f, true,  ERA_BOTH,   320f, D+"ShadowTemple_All.bntx.zs",             D+"ShadowTemple_All.bntx.zs"),
        new Region("spirit",     "Spirit Temple",         "Spirit T.",  0.095f, 0.145f, true,  ERA_BOTH,   300f, D+"SpiritTemple_State00_All.bntx.zs",     D+"SpiritTemple_State01_All.bntx.zs"),
        new Region("time_temple","Temple of Time",        "Time T.",    0.460f, 0.390f, false, 0,          160f, F+"Market_Child_00.bntx.zs",              F+"Market_Adult_00.bntx.zs"),
        new Region("dream_world","Dream World",           "Dream W.",   0.220f, 0.895f, true,  0,          240f, null,                                     null),
    };

    static final Item[] SKULLTULAS = {
        new Item("sk_001", "deku", KIND_SKULLTULA, ERA_CHILD, false, "#1 Compass Room Ledge",
            "3F Compass room — glance to the left wall before crossing the raised platforms.",
            "Trigger the floor switch in the 3F Compass room, hop onto the center platform, clear the Skulltula guarding the left alcove, and climb up to grab the token on the wall."),
        new Item("sk_002", "deku", KIND_SKULLTULA, ERA_CHILD, false, "#2 Basement Vine Wall",
            "B1 water chamber — check the climbing vines right after surfacing.",
            "[Requires: Slingshot] After breaking through the center web into B1, swim out of the pool and look back at the climbable vines leading to 1F. Knock the spider down with the Slingshot and climb for the token."),
        new Item("sk_003", "deku", KIND_SKULLTULA, ERA_CHILD, false, "#3 Basement North Grate",
            "B1 water chamber — scan the iron grating on the northern wall.",
            "[Requires: Slingshot] In the same B1 pool chamber, inspect the tall iron grate along the north side. Snipe the spider with the Slingshot, then jump onto the grating to collect it."),
        new Item("sk_004", "deku", KIND_SKULLTULA, ERA_CHILD, false, "#4 B1 Bombable Alcove",
            "B1 northwest passage — check behind cracked masonry in the Gohma Larva room.",
            "[Requires: Bombs, Boomerang or Slingshot] In the B1 room west of the final webbed pit where three Gohma Larva drop, clear the cracked wall/webbing in the northwest corner to reach the hidden alcove."),
        new Item("sk_005", "field", KIND_SKULLTULA, ERA_BOTH, false, "#5 Eastern Creek Tree",
            "East Hyrule Field near the Kokiri exit — test the lone tree across the creek.",
            "Head just outside Kokiri Forest, cross the narrow creek, and roll straight into the nearby tree trunk to shake loose the spider."),
        new Item("sk_006", "market", KIND_SKULLTULA, ERA_CHILD, false, "#6 Guardhouse Crate",
            "Castle Town entrance — check the cramped pot-filled guard room on the right.",
            "Step through the Castle Town gate and enter the guardhouse immediately to your right. Smash the wooden crate near the bored guard by rolling into it."),
        new Item("sk_007", "castle", KIND_SKULLTULA, ERA_CHILD, false, "#7 Castle Grounds Lone Tree",
            "Hyrule Castle stealth yard — look for a slim tree tucked beside the moat vines.",
            "Climb past the outer gatehouse and slip along the western perimeter past the locked gate. Roll into the narrow tree beside the barrels near the moat vine wall."),
        new Item("sk_008", "ranch", KIND_SKULLTULA, ERA_BOTH, false, "#8 Backyard Tower Tree",
            "Lon Lon Ranch northeast yard — check the tall tree behind the main farmhouse.",
            "Circle behind Talon's farmhouse into the small yard with the wooden lookout tower and roll into the tall, slender tree."),
        new Item("sk_009", "kakariko", KIND_SKULLTULA, ERA_CHILD, false, "#9 Village Entrance Tree",
            "Kakariko entrance plaza — try ramming the big tree right by the gate.",
            "At the main Kakariko entrance where the head carpenter paces by day, roll hard into the large tree trunk to drop the spider."),
        new Item("sk_010", "kakariko", KIND_SKULLTULA, ERA_CHILD, true, "#10 Spider House Exterior",
            "Outside the House of Skulltula — revisit once darkness falls.",
            "Wait until night (or play Sun's Song) and inspect the exterior wall just left of the House of Skulltula doorway."),
        new Item("sk_011", "kakariko", KIND_SKULLTULA, ERA_CHILD, true, "#11 Half-Built Brick Wall",
            "South Kakariko construction site — look up along the brickwork at night.",
            "At night, climb the wooden scaffolding around the unfinished red-brick house near the Cucco pen to reach the spider on the upper wall."),
        new Item("sk_012", "kakariko", KIND_SKULLTULA, ERA_CHILD, true, "#12 Watchtower Ladder",
            "Center of Kakariko — scan the tall wooden lookout tower after sunset.",
            "[Requires: Slingshot] At night, look partway up the ladder of the central watchtower along the road to Death Mountain; shoot it down and climb up for the token."),
        new Item("sk_013", "kakariko", KIND_SKULLTULA, ERA_CHILD, true, "#13 House Behind Potion Shop",
            "Mid-Kakariko — slip around the rear wall of the boy's house at night.",
            "Head south of the watchtower and Potion Shop at night, walk behind the small house there, and check the back exterior wall."),
        new Item("sk_014", "graveyard", KIND_SKULLTULA, ERA_CHILD, false, "#14 Graveyard Soft Soil",
            "Left side of the Graveyard — bring bottled bugs for a soil patch by a tree.",
            "[Requires: Bottled Bugs] Climb the left steps inside the Graveyard to find soft soil behind a small tree. Release a bottled bug (grab one under entry rocks) to flush out the spider."),
        new Item("sk_015", "kokiri", KIND_SKULLTULA, ERA_CHILD, false, "#15 Behind Kokiri Shop",
            "Kokiri Forest — check the shaded ground behind the village shop.",
            "[Requires: Bottled Bugs] Walk around the back of the Kokiri Shop and release a bottled bug into the soft soil patch to force the spider out."),
        new Item("sk_016", "kokiri", KIND_SKULLTULA, ERA_CHILD, true, "#16 Know-It-All Back Wall",
            "Western Kokiri Forest — check behind the Know-It-All Brothers' cabin at night.",
            "Once day/night cycling is active, visit Kokiri Forest at night and look along the back wall of the Know-It-All Brothers' house near the training path."),
        new Item("sk_017", "lost_woods", KIND_SKULLTULA, ERA_CHILD, false, "#17 Overlook Bridge Soil",
            "Lost Woods — go left from the entrance, then head south to the bridge overlook.",
            "[Requires: Bottled Bugs] From the Lost Woods entry, turn left into the lone Skull Kid's clearing, then take the south tunnel to the bridge ledge and drop a bug into the soft soil."),
        new Item("sk_018", "lost_woods", KIND_SKULLTULA, ERA_CHILD, false, "#18 Scrub Meadow Soil",
            "Lost Woods — follow the shortcut route toward the Business Scrub meadow.",
            "[Requires: Bottled Bugs] From the entrance go right, left, right, left, left into the clearing with Business Scrubs and release a bottled bug into the soil beside the large tree."),
        new Item("sk_019", "trail", KIND_SKULLTULA, ERA_CHILD, false, "#19 Dodongo Cavern Entry Soil",
            "Death Mountain Trail — inspect the tunnel floor right after blasting open Dodongo Cavern.",
            "[Requires: Goron Bracelet, Bottled Bugs] Toss a Bomb Flower from the ledge down onto the boulder blocking Dodongo Cavern, then drop a bottled bug into the soil patch just inside."),
        new Item("sk_020", "dodongo", KIND_SKULLTULA, ERA_BOTH, false, "#20 East Corridor Cracked Wall",
            "Dodongo Cavern 1F east wing — blow open the cracked wall past the Baby Dodongos.",
            "[Requires: Goron Bracelet or Bombs] Take the first east hall from the skull foyer. Detonate the cracked wall at the far end (using bombs or a Baby Dodongo blast) and watch for Keese inside."),
        new Item("sk_021", "dodongo", KIND_SKULLTULA, ERA_BOTH, false, "#21 Northwest Chain-Bomb Stairs",
            "Dodongo Cavern 1F northwest — trigger the ring of Bomb Flowers to lower the staircase.",
            "[Requires: Goron Bracelet, Slingshot] Place a spare Bomb Flower into the gap in the flower ring around the tall staircase to collapse it, climb up, and check the upper vine wall."),
        new Item("sk_022", "dodongo", KIND_SKULLTULA, ERA_BOTH, false, "#22 2F Northeast Cracked Wall",
            "Dodongo Cavern 2F northeast — blast the weak stone wall in the upper skull hall.",
            "[Requires: Bombs] Once you obtain the Bomb Bag, bomb the cracked wall in the northeast corner of the 2F main hall; the spider waits past the two pacing Dodongos."),
        new Item("sk_023", "dodongo", KIND_SKULLTULA, ERA_BOTH, false, "#23 Skull Interior Block Room",
            "Dodongo Cavern past the skull mouth — use the pushed block to reach a high cracked wall.",
            "[Requires: Bombs] Inside the room beyond the giant skull, push the stone block down and slide it against the far cracked wall, bomb the wall from on top, and climb into the alcove."),
        new Item("sk_024", "trail", KIND_SKULLTULA, ERA_BOTH, false, "#24 Lower Trail Cracked Wall",
            "Start of Death Mountain Trail — look for fractured rock near the first Red Tektites.",
            "[Requires: Bombs] Shortly past the Kakariko gate on Death Mountain Trail, bomb the cracked rock face along the cliffside to uncover the spider (available day or night)."),
        new Item("sk_025", "goron", KIND_SKULLTULA, ERA_CHILD, false, "#25 Boulder Maze Crate",
            "Goron City top floor — blast into the northwest boulder maze.",
            "[Requires: Bombs] On the upper level of Goron City, bomb through the rock barrier on the left and clear a route through the maze (right, left, straight) to find a crate hiding the spider."),
        new Item("sk_026", "crater", KIND_SKULLTULA, ERA_CHILD, false, "#26 Crater Entrance Crate",
            "Death Mountain Crater top entry — move fast and smash the crates on your left.",
            "Enter the Crater from the summit and sprint straight ahead before the heat ticks down; roll into the farther wooden crate beside the pot on the left."),
        new Item("sk_027", "field", KIND_SKULLTULA, ERA_BOTH, false, "#27 South Woods Secret Grotto",
            "Hyrule Field south of Lon Lon Ranch — look for bombable ground near a Peahat.",
            "[Requires: Bombs, Boomerang or Hookshot] Head to the wooded patch south of Lon Lon Ranch, bomb the cracked earth near the Peahat to drop into a grotto, and snag the high wall token from range."),
        new Item("sk_028", "river", KIND_SKULLTULA, ERA_CHILD, false, "#28 Bean Seller Soil",
            "Lower Zora River — check the soft soil right beside the Magic Bean merchant.",
            "[Requires: Bombs, Bottled Bugs] Blast the boulders blocking Zora River, walk up to the Magic Bean seller, and empty a bottled bug into the soil patch right next to him."),
        new Item("sk_029", "river", KIND_SKULLTULA, ERA_CHILD, true, "#29 Waterfall Climb Vines",
            "Top of Zora River — check behind the climbable vines at the base of the falls at night.",
            "[Requires: Bombs] Near the waterfall entrance to Zora's Domain, drop to the lower platform at night and inspect the back side of the vine-covered rock."),
        new Item("sk_030", "lake", KIND_SKULLTULA, ERA_CHILD, false, "#30 Observatory Soft Soil",
            "Lake Hylia — check the soft soil just outside the Lakeside Laboratory.",
            "[Requires: Bottled Bugs] Release a bottled bug into the soft soil patch right beside the Lake Hylia Observatory wall."),
        new Item("sk_031", "lake", KIND_SKULLTULA, ERA_CHILD, false, "#31 Southwest Shore Tunnel",
            "Lake Hylia southern rim — swim to the far southwest shoreline and look for a crawlspace.",
            "Swim southwest from the central tree island to the southern bank, climb onto the narrow ledge, and squeeze through the rocky tunnel to claim this remake-exclusive Skulltula."),
        new Item("sk_032", "fountain", KIND_SKULLTULA, ERA_CHILD, false, "#32 Southeast Island Tree",
            "Zora's Fountain — wade south past Jabu-Jabu to the grove of slim trees.",
            "After gaining entry to Zora's Fountain, wade to the southern shore near the cracked rock wall and roll into the tall narrow trees until the spider drops."),
        new Item("sk_033", "jabu", KIND_SKULLTULA, ERA_CHILD, false, "#33 Flooded B1 Vine Ledge",
            "Jabu-Jabu's Belly B1 — raise the water in the central sunken chamber and climb west.",
            "After dropping to B1 with Ruto, go north and step on the central switch to flood the room, then climb the western vines to the high ledge beside the pots."),
        new Item("sk_034", "jabu", KIND_SKULLTULA, ERA_CHILD, false, "#34 Pit Room North Wall",
            "Jabu-Jabu's Belly pit room — drop through the blue hole and look north.",
            "[Requires: Boomerang] Clear the tentacles, drop down the blue pit onto the elevated walkway, and throw the Boomerang at the spider crawling along the northern wall."),
        new Item("sk_035", "jabu", KIND_SKULLTULA, ERA_CHILD, false, "#35 Pit Room Side Corridor",
            "Jabu-Jabu's Belly — check the ceiling along the northwest passage off the blue-pit ledge.",
            "[Requires: Boomerang] From the same blue-pit ledge, step into the northwest hallway and check overhead for a second spider within Boomerang reach."),
        new Item("sk_036", "jabu", KIND_SKULLTULA, ERA_CHILD, false, "#36 Pre-Boss Pillar Vines",
            "Jabu-Jabu's Belly final room — inspect the back side of the tall climbable pillar.",
            "[Requires: Boomerang] In the chamber directly before Barinade, walk behind the tall central vine pillar and knock down the spider clinging to its rear vines."),
        new Item("sk_037", "fountain", KIND_SKULLTULA, ERA_CHILD, true, "#37 Nighttime Water Arch",
            "Zora's Fountain — climb onto the stone arch in the water after sunset.",
            "[Requires: Boomerang] Return to Zora's Fountain at night, climb onto the stone archway rising out of the water, and whip the Boomerang at the spider on the opposite wall."),
        new Item("sk_038", "ranch", KIND_SKULLTULA, ERA_CHILD, true, "#38 Farmhouse Upper Window",
            "Lon Lon Ranch — scan the farmhouse exterior beside the corral gate at night.",
            "[Requires: Boomerang] Wait for nightfall at Lon Lon Ranch and toss your Boomerang at the spider perched on the window of the main house near the track gate."),
        new Item("sk_039", "ranch", KIND_SKULLTULA, ERA_BOTH, true, "#39 Southwest Tower Vines",
            "Lon Lon Ranch southwest stone tower — look high up inside after dark.",
            "[Requires: Boomerang or Hookshot] Enter the ruined stone tower in the southwest corner at night and look up toward the high vine ledge to snag the spider from range."),
        new Item("sk_040", "graveyard", KIND_SKULLTULA, ERA_BOTH, true, "#40 Wall Behind Dampe's Hut",
            "Kakariko Graveyard — check the high cliff wall behind Dampe's shack at night.",
            "[Requires: Boomerang or Hookshot] At night, look up along the tall rock face behind Dampe's hut and pull the token down with the Boomerang or Hookshot."),
        new Item("sk_041", "valley", KIND_SKULLTULA, ERA_CHILD, true, "#41 Entrance Plank Stream",
            "Gerudo Valley entry — check underneath the small wooden footbridge at night.",
            "[Requires: Boomerang] Turn day to night at the entrance of Gerudo Valley and drop down by the small wooden plank spanning the shallow pool to find the spider underneath."),
        new Item("sk_042", "valley", KIND_SKULLTULA, ERA_CHILD, false, "#42 Riverbank Cow Alcove Soil",
            "Bottom of Gerudo Valley — glide down with a Cucco to the riverbank ledge.",
            "[Requires: Bottled Bugs] Grab the Cucco near the bridge, glide down to the lower riverbank alcove with the cow, and release a bottled bug into the soft soil patch."),
        new Item("sk_043", "lake", KIND_SKULLTULA, ERA_CHILD, true, "#43 Observatory Rope Bridge",
            "Lake Hylia — cross the rope bridge by the lab at night and glance back.",
            "[Requires: Boomerang] Walk onto the rope bridge outside the Observatory after dark, turn back toward the building wall, and nab the spider with your Boomerang."),
        new Item("sk_044", "kakariko", KIND_SKULLTULA, ERA_ADULT, true, "#44 Impa's House Upper Vines",
            "Adult Kakariko — check high vines along the left side of Impa's house at night.",
            "[Requires: Hookshot] At night as Adult Link, grapple the vines on the left side of Impa's house to reach the upper ledge behind the cow pen where the spider hides."),
        new Item("sk_045", "castle", KIND_SKULLTULA, ERA_ADULT, false, "#45 Ruined Gatehouse Arch",
            "Ganondorf's Castle exterior — inspect the rear of the old stone gatehouse arch.",
            "[Requires: Hookshot] Walk past the ReDeads in ruined Castle Town to Ganondorf's Castle grounds and look high on the back face of the crumbled gatehouse arch over the chasm."),
        new Item("sk_046", "kokiri", KIND_SKULLTULA, ERA_ADULT, true, "#46 Twins' House Roofline",
            "Adult Kokiri Forest — check behind the Twins' House near the Deku Tree path at night.",
            "[Requires: Hookshot] At night as Adult Link, circle behind the Twins' House (closest to the Great Deku Tree clearing) and pull the spider off the high wall with the Hookshot."),
        new Item("sk_047", "lost_woods", KIND_SKULLTULA, ERA_ADULT, false, "#47 Scrub Meadow Bean Ledge",
            "Adult Lost Woods — ride the Magic Bean platform in the Business Scrub clearing.",
            "[Requires: Magic Beans] Plant a Magic Bean in the Business Scrub meadow as Child Link (right, left, right, left, left from entry), then ride the sprouted leaf up to the high ledge as an Adult."),
        new Item("sk_048", "meadow", KIND_SKULLTULA, ERA_ADULT, false, "#48 Maze Top Eastern Wall",
            "Adult Sacred Grove — climb onto the hedge walls and scan the eastern ruins.",
            "[Requires: Hookshot] Take the ladder shortcut near the stairs up onto the top of the maze walls, then look along the tall eastern wall by the large tree roots to Hookshot the spider."),
        new Item("sk_049", "forest", KIND_SKULLTULA, ERA_ADULT, false, "#49 Entrance Tree Canopy",
            "Forest Temple entry — climb the vines and look back toward the top of the tree.",
            "[Requires: Hookshot] Climb the vine-covered tree in the Forest Temple entrance courtyard, turn around at the top ledge, and snipe the spider clinging high on the opposite vines."),
        new Item("sk_050", "forest", KIND_SKULLTULA, ERA_ADULT, false, "#50 Main Hall Blue Window",
            "Forest Temple foyer — go up the north steps and look right.",
            "[Requires: Hookshot] From the central Poe Sister foyer, head straight up the north stairs toward the green stained-glass door and turn right to spot the spider by the blue window."),
        new Item("sk_051", "forest", KIND_SKULLTULA, ERA_ADULT, false, "#51 Northwest Courtyard Balcony",
            "Forest Temple 1F — step along the narrow balcony outside the Boss Key drop-down.",
            "[Requires: Hookshot, Fairy Bow] After straightening the red corridor and dropping from the Boss Key room to the northwest courtyard balcony, edge south past the door and around the corner."),
        new Item("sk_052", "forest", KIND_SKULLTULA, ERA_ADULT, false, "#52 Northeast Courtyard Overlook",
            "Forest Temple — drop from the twisted blue hallway onto the northeast balcony.",
            "[Requires: Hookshot, Fairy Bow] Shoot the frozen eye switch past the Poe rooms to twist the blue corridor, drop through the pit to the northeast courtyard ledge, and check the high wall."),
        new Item("sk_053", "forest", KIND_SKULLTULA, ERA_ADULT, false, "#53 Rotating Basement Alcove",
            "Forest Temple B1 — rotate the basement walls to uncover the southern cubby.",
            "[Requires: Hookshot, Fairy Bow] Take the central elevator down to B1 and push the rotating wall handles until the small southern alcove opens; clear the regular Skulltula to find the gold one right beside it."),
        new Item("sk_054", "castle", KIND_SKULLTULA, ERA_CHILD, false, "#54 Storms Grotto by Tree",
            "Hyrule Castle grounds — summon rain beside the single tree near the southeast wall.",
            "[Requires: Song of Storms, Bombs] As Child Link, play Song of Storms beside the lone tree where Malon stood to open a hidden grotto, then bomb the cracked wall inside."),
        new Item("sk_055", "field", KIND_SKULLTULA, ERA_BOTH, false, "#55 Wetland Era-Link Grotto",
            "Southeast Hyrule Field marsh — bomb a grotto as Child, clear it, then revisit as Adult.",
            "[Requires: Bombs] Bomb the cracked ground near the Peahats in the southeast marsh as Child Link and defeat the normal Skullwalltula inside; return to that same grotto as Adult Link to claim the gold one."),
        new Item("sk_056", "dodongo", KIND_SKULLTULA, ERA_ADULT, false, "#56 East Hall Scarecrow Ledge",
            "Adult Dodongo Cavern — listen for wind on a high ledge in the Baby Dodongo corridor.",
            "[Requires: Hookshot, Scarecrow's Song] Return to Dodongo Cavern as Adult Link, enter the first eastern corridor, play the Scarecrow's Song toward the gusting high ledge, and Hookshot up to Pierre."),
        new Item("sk_057", "goron", KIND_SKULLTULA, ERA_ADULT, true, "#57 Central Platform Backside",
            "Adult Goron City — inspect the rear of the central platform on the middle ring at night.",
            "[Requires: Hookshot] Drop one ring down from the entrance in Adult Goron City at night and check the backside of the elevated central platform."),
        new Item("sk_058", "crater", KIND_SKULLTULA, ERA_CHILD, false, "#58 Bolero Pad Soft Soil",
            "Child Death Mountain Crater — warp to the temple pad with a bottled bug.",
            "[Requires: Bolero of Fire, Bottled Bugs] Learn Bolero of Fire as Adult, return to Child Link, warp to the Crater pad, and quickly release a bug into the nearby soft soil before the heat hurts you."),
        new Item("sk_059", "fire", KIND_SKULLTULA, ERA_ADULT, false, "#59 Time-Block Side Chamber",
            "Fire Temple 1F east lava hall — move the blue Time Block in the northeast corner.",
            "[Requires: Song of Time] Cross the east lava hall to the northeast ledge, play Song of Time to clear the blue block, and fight past the Flying Tiles and Like Like inside."),
        new Item("sk_060", "fire", KIND_SKULLTULA, ERA_ADULT, false, "#60 Boulder Maze Cracked Wall",
            "Fire Temple 3F boulder room — search the northern wall for cracked stone.",
            "[Requires: Bombs] Dodge the rolling boulders in the 3F east maze, follow the northern wall to a fractured section, and bomb it open to expose the spider."),
        new Item("sk_061", "fire", KIND_SKULLTULA, ERA_ADULT, false, "#61 Scarecrow Tower 4F",
            "Fire Temple 3F upper boulder walkway — summon Pierre to ascend the hidden tower.",
            "[Requires: Hookshot, Scarecrow's Song] From the upper boulder-room platforms, turn toward the windy ledge and play the Scarecrow's Song; Hookshot up to 4F and check the top of the climbing grate."),
        new Item("sk_062", "fire", KIND_SKULLTULA, ERA_ADULT, false, "#62 Scarecrow Tower 5F",
            "Fire Temple 5F — keep climbing past the 4F Scarecrow grate to the top chamber.",
            "[Requires: Hookshot, Scarecrow's Song] Continue straight up from the 4F Scarecrow ledge through the door onto 5F to claim the second spider at the summit."),
        new Item("sk_063", "fire", KIND_SKULLTULA, ERA_ADULT, false, "#63 Hammered Foyer Passage",
            "Fire Temple 1F foyer — smash the heavy statue blocking the southeast doorway.",
            "[Requires: Megaton Hammer] Return to the entrance hall with the Megaton Hammer, knock away the statue on the right, and shatter the boulder at the rear of the next room."),
        new Item("sk_064", "trail", KIND_SKULLTULA, ERA_ADULT, true, "#64 Upper Trail Grey Boulder",
            "Adult Death Mountain Trail — smash a grey boulder below the summit at night.",
            "[Requires: Megaton Hammer] Walk slightly downhill from the Death Mountain summit Great Fairy at night and crush the large grey boulder along the cliff wall."),
        new Item("sk_065", "trail", KIND_SKULLTULA, ERA_ADULT, true, "#65 Goron City Exit Boulder",
            "Adult Death Mountain Trail — look for a grey boulder near the old Bomb Flower ledge.",
            "[Requires: Megaton Hammer] Step out of Goron City at night and smash the grey rock sitting near the cliff overlooking Dodongo Cavern."),
        new Item("sk_066", "river", KIND_SKULLTULA, ERA_ADULT, true, "#66 Mid-River Island Ledge",
            "Adult Zora River — climb onto the central island and check the southern overlook at night.",
            "[Requires: Hookshot] Reach the top of the large mid-river island at night (via Magic Bean or Cucco), cross to the south high ledge, and grapple the spider."),
        new Item("sk_067", "river", KIND_SKULLTULA, ERA_ADULT, true, "#67 Upper Falls West Cliff",
            "Adult Zora River — stand by the Domain waterfall at night and scan the western cliff.",
            "[Requires: Hookshot] Climb to the top of Zora River near the entrance waterfall at night, look back west along the high cliff wall, and snag the spider."),
        new Item("sk_068", "domain", KIND_SKULLTULA, ERA_ADULT, false, "#68 Frozen Waterfall Left",
            "Adult Zora's Domain — stand at the top of the frozen falls and look left.",
            "[Requires: Hookshot] Climb up beside the frozen waterfall in Adult Zora's Domain, turn left toward the wall next to the throne stairs, and grapple the spider."),
        new Item("sk_069", "ice", KIND_SKULLTULA, ERA_ADULT, false, "#69 Spinning Scythe Room",
            "Ice Cavern — check high on the southern wall in the twin-blade Silver Rupee chamber.",
            "[Requires: Hookshot] In the first large cavern with two spinning ice blades, dodge the traps and look up along the south wall to pull down the token."),
        new Item("sk_070", "ice", KIND_SKULLTULA, ERA_ADULT, false, "#70 Compass Chamber Pillar",
            "Ice Cavern east wing — look behind the icy pillar next to the Compass chest.",
            "[Requires: Hookshot, Blue Fire] Melt the red ice blocking the east passage off the scythe room with bottled Blue Fire and check behind the frozen pillar beside the Compass chest."),
        new Item("sk_071", "ice", KIND_SKULLTULA, ERA_ADULT, false, "#71 Ice Block Puzzle Entry",
            "Ice Cavern west wing — enter the sliding-block room and immediately turn around.",
            "[Requires: Hookshot, Blue Fire] Melt the red ice leading west from the scythe room, step onto the frozen puzzle floor, and glance back at the low entrance wall."),
        new Item("sk_072", "lake", KIND_SKULLTULA, ERA_ADULT, false, "#72 Observatory Pool Crate",
            "Adult Lake Hylia Lab — sink to the bottom of the deep tank and smash the crate.",
            "[Requires: Iron Boots, Zora Tunic, Hookshot] Equip the Iron Boots inside the Lakeside Observatory to drop to the tank floor, roll into the sunken crate, and Hookshot the spider."),
        new Item("sk_073", "water", KIND_SKULLTULA, ERA_ADULT, false, "#73 Central Tower B1",
            "Water Temple — dive beneath the floating block inside the central pillar.",
            "[Requires: Iron Boots, Zora Tunic, Hookshot] Raise the water to 2F, sink under the raised block in the center tower into B1, hit the switch to open the hatch, and climb up."),
        new Item("sk_074", "water", KIND_SKULLTULA, ERA_ADULT, false, "#74 East Wing Cracked Wall",
            "Water Temple 1F east — float up in Ruto's room and bomb the weak stone.",
            "[Requires: Iron Boots, Zora Tunic, Bombs] With water at 2F, swim up inside the east chamber where you met Ruto, bomb the cracked wall on the ledge, and check the rear corner."),
        new Item("sk_075", "water", KIND_SKULLTULA, ERA_ADULT, false, "#75 Whirlpool River Tunnel",
            "Water Temple 2F — watch the rocky ceiling as the river tunnel bends south.",
            "[Requires: Iron Boots, Zora Tunic, Longshot] After earning the Longshot, drop into the fast-flowing river cavern past Shadow Link; where the current bends south, look back up above the water."),
        new Item("sk_076", "water", KIND_SKULLTULA, ERA_ADULT, false, "#76 Central Tower Upper Ceiling",
            "Water Temple central tower — ride the hook targets all the way to the top.",
            "[Requires: Iron Boots, Zora Tunic, Longshot] Enter the central tower at low water, climb to the mid-level, and chain the upper targets with the Longshot to reach the spider near the ceiling."),
        new Item("sk_077", "water", KIND_SKULLTULA, ERA_ADULT, false, "#77 Rolling Boulder Waterfall",
            "Water Temple north wing — inspect the shaft above the rolling boulders.",
            "[Requires: Iron Boots, Zora Tunic, Longshot] In the flooded boulder-dodging trenches north of the main hall, look up opposite the waterfall where the boulders drop."),
        new Item("sk_078", "lake", KIND_SKULLTULA, ERA_ADULT, true, "#78 Central Island Great Tree",
            "Adult Lake Hylia — check the upper trunk vines of the big island tree at night.",
            "[Requires: Longshot] After restoring the lake water, visit the central warp-pad island at night and Longshot up to the vines near the top of the giant tree."),
        new Item("sk_079", "well", KIND_SKULLTULA, ERA_CHILD, false, "#79 Northeast Invisible Pit Room",
            "Bottom of the Well — enter the northeast doorway using the Lens of Truth.",
            "[Requires: Song of Storms, Lens of Truth] From the main perimeter walkway, cross the northeast room's hidden pitfalls with the Lens of Truth and check the wall behind the Like Like."),
        new Item("sk_080", "well", KIND_SKULLTULA, ERA_CHILD, false, "#80 Locked Northeast Chamber",
            "Bottom of the Well — unlock the northeast door inside the central square.",
            "[Requires: Song of Storms, Lens of Truth] Grab the hidden Small Key in the southeast false wall, unlock the northeast door inside the central hub, and cross the invisible bridge."),
        new Item("sk_081", "well", KIND_SKULLTULA, ERA_CHILD, false, "#81 Locked Northwest Chamber",
            "Bottom of the Well — dive west for a key, then unlock the northwest hub door.",
            "[Requires: Song of Storms, Lens of Truth] After draining the well's water, dive through the western tunnel, burn the coffins for a Small Key, and unlock the northwest room inside the central square."),
        new Item("sk_082", "shadow", KIND_SKULLTULA, ERA_ADULT, false, "#82 B3 Invisible Scythe Room",
            "Shadow Temple B3 east — hover across the hidden platforms past the guillotines.",
            "[Requires: Lens of Truth, Hover Boots] After the Stalfos on B3, take the eastern Hover Boots gap, clear the enemies in the invisible-blade room, and claim the spider behind the unlocked door."),
        new Item("sk_083", "shadow", KIND_SKULLTULA, ERA_ADULT, false, "#83 B3 Falling Spike Cage",
            "Shadow Temple B3 west — use the sliding block to climb above the spike ceiling.",
            "[Requires: Lens of Truth, Hover Boots] Clear the west Silver Rupee puzzle on B3, push the stone block through the falling spikes to climb atop it, and look back at the upper wall."),
        new Item("sk_084", "shadow", KIND_SKULLTULA, ERA_ADULT, false, "#84 B3 Wind Corridor Pit",
            "Shadow Temple B3 north — peer into the chasm along the wind-fan hall.",
            "[Requires: Lens of Truth, Hover Boots] In the fan corridor past the north Silver Rupee doors, pause at the Hover Boots gap, spot the spider clinging below the lip, and snipe it from the far side."),
        new Item("sk_085", "shadow", KIND_SKULLTULA, ERA_ADULT, false, "#85 Ship Dock Scarecrow Wall",
            "Shadow Temple B4 — summon Pierre atop the shortcut cage near the ghost ship.",
            "[Requires: Lens of Truth, Hover Boots, Scarecrow's Song] At the skeletal ship dock on B4, face the straw gust atop the large cage, play Scarecrow's Song, and Hookshot across to the wall spider."),
        new Item("sk_086", "shadow", KIND_SKULLTULA, ERA_ADULT, false, "#86 B4 Spinning Skulls",
            "Shadow Temple B4 west — bomb the three giant spinning skulls past the invisible maze.",
            "[Requires: Lens of Truth, Hover Boots, Bombs] Ride the ghost ship across, navigate the invisible-wall maze to the far west room, and toss a bomb into each spinning skull until the spider pops out."),
        new Item("sk_087", "valley", KIND_SKULLTULA, ERA_ADULT, true, "#87 Behind Carpenter Tent",
            "Adult Gerudo Valley — cross the broken bridge and check the rocks behind the tent at night.",
            "[Requires: Epona or Longshot] Leap or Longshot across the collapsed canyon bridge at night and check the ruined wall directly behind the carpenters' tent."),
        new Item("sk_088", "valley", KIND_SKULLTULA, ERA_ADULT, true, "#88 South Canyon Stone Arch",
            "Adult Gerudo Valley — look up inside the natural rock arch south of the camp at night.",
            "[Requires: Epona or Longshot] On the western side of the broken bridge at night, walk south toward the hammer boulders and inspect the underside of the stone arch overhead."),
        new Item("sk_089", "fortress", KIND_SKULLTULA, ERA_ADULT, true, "#89 Upper Northeast Wall",
            "Gerudo Fortress — check beside the high red-draped doorway in the northeast at night.",
            "[Requires: Longshot] After earning the Gerudo Membership Card, climb to the upper northeast tier at night and Longshot the spider to the right of the red-curtained entrance."),
        new Item("sk_090", "fortress", KIND_SKULLTULA, ERA_ADULT, true, "#90 Archery Range Far Target",
            "Gerudo Fortress archery course — inspect the backside of the tall northeast target at night.",
            "[Requires: Longshot] Ride out to the horseback archery field at night and check behind the tallest elevated target in the northeast corner."),
        new Item("sk_091", "wasteland", KIND_SKULLTULA, ERA_BOTH, true, "#91 Desert Shelter Basement",
            "Mirage Desert — descend the ladder inside the stone shelter halfway across.",
            "[Requires: Longshot] Cross the quicksand river and follow the flags to the stone shelter ruin; climb down the interior ladder to find the spider in the cellar."),
        new Item("sk_092", "colossus", KIND_SKULLTULA, ERA_ADULT, true, "#92 Northern Cliff Face",
            "Evil Desert Colossus — scan the north cliffside near the circling Guay at night.",
            "[Requires: Longshot] Turn day to night at the Desert Colossus and check the northern canyon wall where flocks of Guay gather."),
        new Item("sk_093", "colossus", KIND_SKULLTULA, ERA_CHILD, false, "#93 Spirit Temple Entry Soil",
            "Child Desert Colossus — release a bug into the soft soil beside the temple archway.",
            "[Requires: Requiem of Spirit, Bottled Bugs] Warp to the Colossus as Child Link and drop a bottled bug into the soil patch by the Spirit Temple doorway (plant a Magic Bean here too!)."),
        new Item("sk_094", "spirit", KIND_SKULLTULA, ERA_CHILD, false, "#94 Child Wing Mesh Wall",
            "Spirit Temple 1F child wing — look along the tall grate wall with the Keese.",
            "[Requires: Boomerang] Crawl through the northwest child tunnel, take the right door into the room with the large metal fence, and knock down the spider with your Boomerang."),
        new Item("sk_095", "spirit", KIND_SKULLTULA, ERA_CHILD, false, "#95 Colossus Statue Base",
            "Spirit Temple 2F — check the lower corner beside the giant seated statue.",
            "[Requires: Boomerang] Enter the grand statue chamber on 2F as Child Link and inspect the bottom-right corner next to the statue's crossed legs."),
        new Item("sk_096", "spirit", KIND_SKULLTULA, ERA_CHILD, false, "#96 Upper Corridor Doorframe",
            "Spirit Temple 3F — step into the south corridor past the Beamos sun room and look back.",
            "[Requires: Boomerang] From 3F in the statue hall, go southwest through the sunlight/Beamos chamber into the south corridor, then turn around and look above the doorway."),
        new Item("sk_097", "colossus", KIND_SKULLTULA, ERA_ADULT, true, "#97 Northeast Plateau Bean",
            "Adult Desert Colossus — ride the sprouted Magic Bean leaf up to the northeast mesa at night.",
            "[Requires: Magic Beans] Plant a Magic Bean outside the Spirit Temple as Child Link, then return as Adult Link at night and ride the floating leaf to the high northeast plateau."),
        new Item("sk_098", "spirit", KIND_SKULLTULA, ERA_ADULT, false, "#98 Boulder Half-Pipe Alcove",
            "Spirit Temple adult wing — check the left alcove past the blue block in the boulder room.",
            "[Requires: Silver Gauntlets] Push the heavy block in the northeast adult wing to enter the rolling-boulder room, then check the open alcove on the left past the blue block."),
        new Item("sk_099", "spirit", KIND_SKULLTULA, ERA_ADULT, false, "#99 Statue Hall Scarecrow",
            "Spirit Temple 3F — listen for wind on the upper-west side of the giant statue room.",
            "[Requires: Silver Gauntlets, Longshot, Scarecrow's Song] On 3F of the statue chamber, look toward the upper-left ledge with blowing air, summon Pierre with Scarecrow's Song, and Longshot over."),
        new Item("sk_100", "fountain", KIND_SKULLTULA, ERA_ADULT, false, "#100 Gauntlets Hidden Cave",
            "Adult Zora's Fountain — lift the obsidian boulders near the Great Fairy island.",
            "[Requires: Silver Gauntlets, Lens of Truth] Use the Silver Gauntlets to clear the heavy dark boulders beside the Great Fairy entrance, climb through the invisible-Skulltula cave, and look back at the top."),
    };

    static final Item[] HEART_PIECES = {
        new Item("hp_01", "ranch", KIND_HEART, ERA_CHILD, false, "#1 Ranch Tower Crate Maze",
            "Lon Lon Ranch southwest stone tower — rearrange the milk crates inside.",
            "Enter the ruined tower in the southwest corner of Lon Lon Ranch and pull out the middle column of milk crates to expose a crawlspace hiding the Heart Piece."),
        new Item("hp_02", "kakariko", KIND_HEART, ERA_BOTH, false, "#2 Rooftop Looker",
            "Kakariko Village — find a way up onto the red roof near the watchtower.",
            "Carry a Cucco up to the windmill ledge (or climb behind the windmill via the fence) and glide onto the rooftop where the resting man hands over the Heart Piece."),
        new Item("hp_03", "graveyard", KIND_HEART, ERA_CHILD, false, "#3 Dampe's Gravedigging Tour",
            "Kakariko Graveyard at night — pay Dampe 10 Rupees to dig at soft dirt patches.",
            "[Requires: Rupees] Visit the Graveyard at night and join Dampe's tour; guide him to the soft dirt patches (10 Rupees per dig) until he unearths the Heart Piece."),
        new Item("hp_04", "graveyard", KIND_HEART, ERA_BOTH, false, "#4 Southern Grave Chest",
            "Kakariko Graveyard — check the southernmost tombstone in the row below the Royal Tomb.",
            "Pull back the grave at the far south end of the row below the Royal Family's Tomb and drop inside to open the unguarded chest."),
        new Item("hp_05", "market", KIND_HEART, ERA_CHILD, false, "#5 Return Richard the Dog",
            "Hyrule Castle Town at night — reunite the lost white puppy with his owner.",
            "At night after opening the Death Mountain gate, walk down the alley past the Bombchu Shop to find Richard the white dog and lead him back to his owner."),
        new Item("hp_06", "lost_woods", KIND_HEART, ERA_CHILD, false, "#6 Lone Skull Kid Serenade",
            "Lost Woods left clearing — share a familiar forest tune with the Skull Kid.",
            "[Requires: Saria's Song] Take the left path from the Lost Woods entrance, hop onto the short stump facing the Skull Kid, and play Saria's Song."),
        new Item("hp_07", "lost_woods", KIND_HEART, ERA_CHILD, false, "#7 Twin Skull Kids Jam",
            "Lost Woods right clearing — match the melodies of the two Skull Kids below.",
            "[Requires: Fairy Ocarina] Go right from the Lost Woods entrance, drop to the lower path, and clear all three call-and-response memory rounds with the two Skull Kids."),
        new Item("hp_08", "goron", KIND_HEART, ERA_CHILD, false, "#8 Spinning Goron Pot",
            "Goron City bottom floor — get the giant urn spinning, then toss a bomb inside.",
            "[Requires: Bombs] Light the torches around the giant bottom-tier pot with a Deku Stick so it spins, then throw a bomb from the upper plank so it stops on the happy face."),
        new Item("hp_09", "crater", KIND_HEART, ERA_BOTH, false, "#9 Inner Crater Wall Alcove",
            "Death Mountain Crater top entry — climb down the mesh wall on the right side.",
            "From the summit Crater entrance, dash right between the boulders before heat damage builds and climb down the grated wall into the recessed alcove."),
        new Item("hp_10", "crater", KIND_HEART, ERA_CHILD, false, "#10 Crater Scrub Merchant",
            "Child Death Mountain Crater — sprint northwest to the ledge by the broken bridge.",
            "[Requires: 100 Rupees] Enter the Crater from the summit as Child Link, race down the northwest slope to the Business Scrub beside the broken bridge, and buy the Heart Piece for 100 Rupees."),
        new Item("hp_11", "kakariko", KIND_HEART, ERA_BOTH, false, "#11 Impa's House Cow Cage",
            "Kakariko Village — drop into the fenced upper loft behind Impa's house.",
            "Catch a ride from Kaepora Gaebora atop Death Mountain Trail onto Impa's roof (or Hookshot up as Adult), then drop off the rear edge into the sealed cow pen."),
        new Item("hp_12", "market", KIND_HEART, ERA_CHILD, false, "#12 Bombchu Bowling Prize",
            "Hyrule Castle Town — win a round at the Bombchu Bowling Alley when the Heart is featured.",
            "[Requires: Bombs] After clearing Dodongo's Cavern, play Bombchu Bowling in Castle Town (10 Rupees) and sink 3 goals within 10 Bombchus while the Heart Piece is the active reward."),
        new Item("hp_13", "river", KIND_HEART, ERA_BOTH, false, "#13 Mid-River Island Ledge",
            "Zora River — glide with a Cucco onto the high perch of the central island.",
            "[Requires: Bombs] Carry the Cucco from near the river entrance up the eastern bank and float back southwest onto the elevated ledge atop the mid-river island."),
        new Item("hp_14", "river", KIND_HEART, ERA_BOTH, false, "#14 Upper Waterfall Platform",
            "Top of Zora River — bring a Cucco all the way up to cross to the tiny west pillar.",
            "[Requires: Bombs] Keep carrying the Zora River Cucco up to the high ledge near the Zora's Domain waterfall, then glide northwest onto the isolated pillar."),
        new Item("hp_15", "domain", KIND_HEART, ERA_CHILD, false, "#15 Waterfall Brazier Sprint",
            "Child Zora's Domain — light every unlit brazier from the throne room down behind the falls.",
            "[Requires: Deku Stick] Ignite a Deku Stick by King Zora's room and quickly light the staircase torches, the pool torches, and the final pair behind the waterfall to spawn the chest."),
        new Item("hp_16", "lake", KIND_HEART, ERA_CHILD, false, "#16 Fishing Pond Record Catch",
            "Child Lake Hylia — land a lunker fish (50 cm+) at the Fishing Pond.",
            "[Requires: Rupees] Rent a rod at the Lake Hylia Fishing Pond as Child Link, cast near the biggest fish by the sunken log, reel steadily with ZR while steering against its runs, and weigh it."),
        new Item("hp_17", "valley", KIND_HEART, ERA_BOTH, false, "#17 Canyon Ledge Chest",
            "Gerudo Valley — float across the canyon gap with a Cucco to a lone chest.",
            "[Requires: Cucco] Grab the Cucco near the Gerudo Valley entrance, leap off the canyon edge, and glide over to the wooden crate/chest platform clinging to the opposite cliff."),
        new Item("hp_18", "valley", KIND_HEART, ERA_BOTH, false, "#18 Behind the Canyon Waterfall",
            "Bottom of Gerudo Valley — glide down to the riverbank and climb behind the falls.",
            "[Requires: Cucco] Float down to the lower riverbank alcove with a Cucco, head north behind the thundering waterfall, and climb the hidden ladder to the Heart Piece."),
        new Item("hp_19", "graveyard", KIND_HEART, ERA_ADULT, false, "#19 Graveyard Bean Ledge",
            "Adult Graveyard — ride a Magic Bean leaf up to the high northern ruins.",
            "[Requires: Magic Beans] Plant a Magic Bean in the Graveyard soft soil as Child Link, then return as Adult Link to ride the floating plant straight onto the raised cliff."),
        new Item("hp_20", "kakariko", KIND_HEART, ERA_BOTH, false, "#20 Windmill rafters",
            "Inside Kakariko Windmill — reach the high rotating platform via the Graveyard exit.",
            "[Requires: Hookshot] Finish Dampe's Ghost Race in the Adult Graveyard, grapple across to the windmill exit tunnel, and time a jump across the turning blades to the ledge."),
        new Item("hp_21", "graveyard", KIND_HEART, ERA_ADULT, false, "#21 Dampe Ghost Race (<1:00)",
            "Adult Graveyard — beat Dampe's Ghost Race in under 60 seconds.",
            "[Requires: Hookshot] Challenge Dampe a second time after winning the Hookshot and finish under 1:00 by sprinting cleanly past his flames (Longshot makes the final stairs effortless)."),
        new Item("hp_22", "lake", KIND_HEART, ERA_ADULT, false, "#22 Observatory Rooftop",
            "Adult Lake Hylia — ride the Magic Bean outside the lab up to the roof.",
            "[Requires: Magic Beans] Plant a Magic Bean outside the Lakeside Observatory as Child Link; return as Adult Link, ride the leaf to the roof, and climb the ladder."),
        new Item("hp_23", "field", KIND_HEART, ERA_CHILD, false, "#23 Moat Grotto Password Scrub",
            "East of Castle Town gate — bomb a moat grotto and learn the Scrub's password across eras.",
            "[Requires: Bombs, Rupees] Bomb the ground east of Castle Town's gate to find a Scrub asking for a password. Inspect the fairy script on the nearby tree as Adult Link, then return as Child to buy it."),
        new Item("hp_24", "field", KIND_HEART, ERA_CHILD, false, "#24 Gerudo Outcropping Chest",
            "West Hyrule Field near Gerudo Valley — inspect the locked chest beneath the rocks across eras.",
            "Check the sealed chest beneath the rocky overhang near Gerudo Valley as Child, read the future clue beside the opened chest as Adult, then return as Child to claim it."),
        new Item("hp_25", "river", KIND_HEART, ERA_CHILD, false, "#25 Rain for the River Frogs",
            "Child Zora River — bring a rainstorm to the singing frogs on the log.",
            "[Requires: Song of Storms] Stand on the log overlooking the frogs along Zora River as Child Link and play the Song of Storms."),
        new Item("hp_26", "river", KIND_HEART, ERA_CHILD, false, "#26 Zora River Frog Choir",
            "Child Zora River — perform every non-warp melody for the frogs, then ace their fly game.",
            "[Requires: All 6 Non-Warp Songs] Play Zelda's Lullaby, Epona's, Saria's, Sun's, Time, and Storms for the frogs, then match each frog's note as flies hover over them."),
        new Item("hp_27", "kakariko", KIND_HEART, ERA_BOTH, false, "#27 50 Gold Skulltula Reward",
            "Kakariko House of Skulltula — redeem 50 tokens with the cursed father.",
            "[Requires: 50 Gold Skulltulas] Collect at least 50 Gold Skulltula tokens and speak to the father inside the House of Skulltula in Kakariko Village."),
        new Item("hp_28", "trail", KIND_HEART, ERA_ADULT, false, "#28 Above Dodongo Cavern",
            "Adult Death Mountain Trail — ride the Magic Bean planted outside Dodongo Cavern.",
            "[Requires: Magic Beans] Plant a Magic Bean in the soil outside Dodongo Cavern as Child Link, then ride the adult leaf up to the high ledge directly overhead."),
        new Item("hp_29", "crater", KIND_HEART, ERA_ADULT, false, "#29 Volcano Pillar Bean Ride",
            "Adult Death Mountain Crater — ride a Magic Bean from the Bolero warp pad.",
            "[Requires: Magic Beans, Bolero of Fire] Warp to the Crater as Child Link, plant a Magic Bean by the Bolero pad, and ride the floating plant as Adult Link onto the central spire."),
        new Item("hp_30", "fountain", KIND_HEART, ERA_ADULT, false, "#30 Frozen Fountain Icebergs",
            "Adult Zora's Fountain — hop across the drifting ice floes toward the northeast.",
            "As Adult Link, carefully jump across the floating icebergs in frozen Zora's Fountain to reach the Heart Piece resting in the northeast corner."),
        new Item("hp_31", "fountain", KIND_HEART, ERA_ADULT, false, "#31 Sunken Fountain Floor",
            "Adult Zora's Fountain — sink straight to the lakebed with heavy boots.",
            "[Requires: Iron Boots, Zora Tunic] Equip the Iron Boots (and Zora Tunic to breathe safely) and drop to the floor of Zora's Fountain inside the ring of Green Rupees."),
        new Item("hp_32", "lake", KIND_HEART, ERA_ADULT, false, "#32 Observatory 9m Deep Dive",
            "Adult Lake Hylia Lab — touch the very bottom of the scientist's tank without Iron Boots.",
            "[Requires: Golden Scale] Win the Golden Scale at the Adult Fishing Pond, dive unaided to the 9-meter bottom of the Observatory pool, and talk to the scientist."),
        new Item("hp_33", "market", KIND_HEART, ERA_CHILD, false, "#33 Treasure Chest Shop",
            "Child Castle Town at night — peek through locked chests before choosing.",
            "[Requires: Lens of Truth] Enter the Treasure Chest Shop in Castle Town at night and use the Lens of Truth to spot the key in every room until the final chest."),
        new Item("hp_34", "fortress", KIND_HEART, ERA_ADULT, false, "#34 Fortress Rooftop Chest",
            "Gerudo Fortress upper roofs — summon Pierre across the wide rooftop gap.",
            "[Requires: Longshot, Scarecrow's Song] Climb the southeast rooftops, double back north to the wide chasm, summon Pierre with Scarecrow's Song, and Longshot to the chest on the left."),
        new Item("hp_35", "fortress", KIND_HEART, ERA_ADULT, false, "#35 Horseback Archery (750+)",
            "Gerudo Fortress archery range — break 750 points from horseback.",
            "[Requires: Epona, Fairy Bow] After befriending the Gerudo, ride Epona to the southeast archery range and score 750+ points across the pots and targets."),
        new Item("hp_36", "colossus", KIND_HEART, ERA_ADULT, false, "#36 Colossus Stone Arch",
            "Adult Desert Colossus — ride the Spirit Temple Magic Bean over the stone arch.",
            "[Requires: Magic Beans] Plant a Magic Bean outside the Spirit Temple as Child Link, then ride the floating plant as Adult Link and hop off atop the stone archway."),
    };

    static Region regionById(String id) {
        if (id == null) return null;
        for (Region r : REGIONS) {
            if (r.id.equals(id)) return r;
        }
        return null;
    }

    /** Maps a live engine area/scene string (e.g. "Graveyard_Adult", "DreamWorld/EnemyMuseum") to a map region ID. */
    static String matchRegionId(String raw) {
        if (raw == null || raw.isEmpty()) return null;
        String s = raw.toLowerCase();
        if (s.contains("dreamworld") || s.contains("museum")) return "dream_world";
        if (s.contains("fairy")) return null;   // a Great Fairy's fountain: no map (not Zora's Fountain)
        if (s.contains("timetemple") || s.contains("templeoftime")) return "time_temple";
        if (s.contains("deku")) return "deku";
        if (s.contains("dodongo")) return "dodongo";
        if (s.contains("jabu")) return "jabu";
        if (s.contains("foresttemple") || s.contains("forest_temple")) return "forest";
        if (s.contains("firetemple") || s.contains("fire_temple")) return "fire";
        if (s.contains("icecavern") || s.contains("ice_cavern")) return "ice";
        if (s.contains("watertemple") || s.contains("water_temple")) return "water";
        if (s.contains("well")) return "well";
        if (s.contains("shadowtemple") || s.contains("shadow_temple")) return "shadow";
        if (s.contains("spirittemple") || s.contains("spirit_temple")) return "spirit";
        if (s.contains("kokiri")) return "kokiri";
        if (s.contains("lostwood") || s.contains("lost_wood")) return "lost_woods";
        if (s.contains("meadow") || s.contains("grove")) return "meadow";
        if (s.contains("graveyard")) return "graveyard";
        if (s.contains("kakariko")) return "kakariko";
        if (s.contains("crater")) return "crater";
        if (s.contains("goron")) return "goron";
        if (s.contains("deathmountain") || s.contains("trail")) return "trail";
        if (s.contains("fountain")) return "fountain";
        if (s.contains("domain")) return "domain";
        if (s.contains("river") || s.contains("zora")) return "river";
        if (s.contains("lake") || s.contains("hylia") || s.contains("fishing") || s.contains("pond") || s.contains("laboratory")) return "lake";
        if (s.contains("colossus")) return "colossus";
        if (s.contains("wasteland") || s.contains("mirage")) return "wasteland";
        if (s.contains("fortress")) return "fortress";
        if (s.contains("gerudo") || s.contains("valley")) return "valley";
        if (s.contains("ranch") || s.contains("lonlon")) return "ranch";
        if (s.contains("castle") || s.contains("ganon")) return "castle";
        if (s.contains("market") || s.contains("castletown")) return "market";
        if (s.contains("field")) return "field";
        return null;
    }

    /** Formats an engine area string like "Graveyard/Graveyard_Adult" into a readable label. */
    static String formatAreaLabel(String raw) {
        if (raw == null || raw.isEmpty()) return "";
        String s = raw;
        int slash = s.lastIndexOf('/');
        if (slash >= 0 && slash + 1 < s.length()) s = s.substring(slash + 1);
        String era = "";
        if (s.endsWith("_Adult")) { era = " (Adult)"; s = s.substring(0, s.length() - 6); }
        else if (s.endsWith("_Child")) { era = " (Child)"; s = s.substring(0, s.length() - 6); }
        s = s.replace('_', ' ');
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (i > 0 && Character.isUpperCase(c) && Character.isLowerCase(s.charAt(i - 1))) sb.append(' ');
            sb.append(c);
        }
        return sb.toString().trim() + era;
    }

    static final class Song {
        final String name;
        final String notes;
        final String effect;
        final boolean warp;
        final String targetRegionId;

        Song(String name, String notes, String effect, boolean warp, String targetRegionId) {
            this.name = name;
            this.notes = notes;
            this.effect = effect;
            this.warp = warp;
            this.targetRegionId = targetRegionId;
        }
    }

    static final Song[] SONGS = {
        new Song("Zelda's Lullaby",      "Y \u00B7 X \u00B7 A   Y \u00B7 X \u00B7 A", "Royal switches & Great Fairies", false, null),
        new Song("Epona's Song",         "X \u00B7 Y \u00B7 A   X \u00B7 Y \u00B7 A", "Summon Epona / Cow Milk",        false, null),
        new Song("Saria's Song",         "R \u00B7 A \u00B7 Y   R \u00B7 A \u00B7 Y", "Talk to Saria / Darunia",        false, null),
        new Song("Sun's Song",           "A \u00B7 R \u00B7 X   A \u00B7 R \u00B7 X", "Toggle Day / Night",             false, null),
        new Song("Song of Time",         "A \u00B7 L \u00B7 R   A \u00B7 L \u00B7 R", "Move Time Blocks",               false, null),
        new Song("Song of Storms",       "L \u00B7 R \u00B7 X   L \u00B7 R \u00B7 X", "Summon rain / Secret Grottos",   false, null),
        new Song("Minuet of Forest",     "L \u00B7 X \u00B7 Y \u00B7 A \u00B7 Y \u00B7 A", "Warp: Sacred Grove",       true,  "meadow"),
        new Song("Bolero of Fire",       "R \u00B7 L \u00B7 R \u00B7 L \u00B7 A \u00B7 R \u00B7 A \u00B7 R", "Warp: Death Mountain Crater", true, "crater"),
        new Song("Serenade of Water",    "L \u00B7 R \u00B7 A \u00B7 A \u00B7 Y", "Warp: Lake Hylia",                 true,  "lake"),
        new Song("Nocturne of Shadow",   "Y \u00B7 A \u00B7 A \u00B7 L \u00B7 Y \u00B7 A \u00B7 R", "Warp: Graveyard", true, "graveyard"),
        new Song("Requiem of Spirit",    "L \u00B7 R \u00B7 L \u00B7 A \u00B7 R \u00B7 L", "Warp: Evil Desert Colossus", true, "colossus"),
        new Song("Prelude of Light",     "X \u00B7 A \u00B7 X \u00B7 A \u00B7 Y \u00B7 X", "Warp: Temple of Time",      true,  "time_temple"),
    };

    static final class Milestone {
        final int count;
        final String reward;
        Milestone(int count, String reward) { this.count = count; this.reward = reward; }
    }

    // The 10 soft-soil patches (2026-12-20, build 693). Plant a Magic Bean as Child (the Bean Seller at the Zora River entrance sells 10, 10 Rupees more each time); as Adult
    // the leaf carries Link to the reward. A bug released on nine of them also brings out a Gold Skulltula (the Skulltula entries list those tokens on their own)
    static final Item[] BEANS = {
        new Item("bn_01", "river", KIND_BEAN, ERA_BOTH, false, "Bean #1: Beside the Bean Seller",
            "Zora River entrance — the soil right next to the man selling beans.",
            "Buy the first bean from the Bean Seller past the boulders at the Zora River entrance and plant it in the patch beside him. As Adult, the leaf gives a ride along the river. This is the one patch with no Skulltula."),
        new Item("bn_02", "kokiri", KIND_BEAN, ERA_BOTH, false, "Bean #2: Behind the Kokiri Shop",
            "Kokiri Forest — the patch tucked behind the village shop.",
            "Plant a bean in the soft soil behind the Kokiri Shop as Child (drop a bug in it first for the Gold Skulltula). As Adult, ride the leaf up to the raised route above the village."),
        new Item("bn_03", "lost_woods", KIND_BEAN, ERA_BOTH, false, "Bean #3: Lost Woods Bridge Clearing",
            "Lost Woods — go left past the Skull Kid and through the hollow log.",
            "From the Lost Woods entrance take the left path past the Skull Kid and through the hollow log to the bridge-side clearing. Plant as Child (a bug brings out a Gold Skulltula); as Adult the leaf rides above the bridge."),
        new Item("bn_04", "lost_woods", KIND_BEAN, ERA_BOTH, false, "Bean #4: Forest Stage Clearing",
            "Lost Woods — the clearing with the Forest Stage grotto, behind a Business Scrub.",
            "From the entrance go right, left, right, left, left to the clearing with the Forest Stage grotto; the patch is behind the Business Scrub. Plant as Child (bug: Gold Skulltula). As Adult, ride to the high ledge, where a night-time Skulltula waits."),
        new Item("bn_05", "graveyard", KIND_BEAN, ERA_BOTH, false, "Bean #5: Graveyard Ledge Patch",
            "Graveyard — soft soil below the high shelf with a crate.",
            "Plant a bean in the Graveyard's soft soil as Child (bug: Gold Skulltula). As Adult, the leaf carries Link to the high shelf, where a crate holds a Piece of Heart."),
        new Item("bn_06", "trail", KIND_BEAN, ERA_BOTH, false, "Bean #6: Dodongo's Cavern Entrance",
            "Death Mountain Trail — the patch by the cavern mouth.",
            "Plant a bean beside the entrance to Dodongo's Cavern as Child (bug: Gold Skulltula). As Adult, ride the leaf to the ledge above the cavern with a Piece of Heart."),
        new Item("bn_07", "lake", KIND_BEAN, ERA_BOTH, false, "Bean #7: Lakeside Laboratory",
            "Lake Hylia — the soil at the laboratory entrance.",
            "Plant a bean at the entrance of the Lakeside Laboratory as Child (bug: Gold Skulltula). As Adult, the leaf reaches the laboratory roof and its Piece of Heart."),
        new Item("bn_08", "crater", KIND_BEAN, ERA_BOTH, false, "Bean #8: Crater Warp Pad",
            "Death Mountain Crater — beside the warp pedestal.",
            "[Requires: Bolero of Fire, learned as Adult] Warp in as Child and plant the bean beside the warp pedestal (bug: Gold Skulltula). As Adult, ride to the central rock spire's Piece of Heart."),
        new Item("bn_09", "valley", KIND_BEAN, ERA_BOTH, false, "Bean #9: Lower Canyon Bank",
            "Gerudo Valley — down on the riverbank below the bridge.",
            "Glide down to the lower bank with a Cucco before the bridge and plant the bean there as Child (bug: Gold Skulltula). As Adult, the leaf is the way back up out of the canyon."),
        new Item("bn_10", "colossus", KIND_BEAN, ERA_BOTH, false, "Bean #10: Outside the Spirit Temple",
            "Desert Colossus — the patch beside the temple entrance.",
            "[Requires: Requiem of Spirit, learned as Adult] Warp in as Child and plant the bean beside the Spirit Temple entrance (bug: Gold Skulltula). As Adult, ride to the stone arch's Piece of Heart and a high Skulltula."),
    };

    static final Item[] UPGRADES = {
        // 5 Empty Bottles
        new Item("up_bot1", "market", KIND_UPGRADE, ERA_CHILD, false, "Bottle #1: Potion Shop Errand",
            "Child Castle Town — talk to the Potion Shop clerk for a bug-catching task.",
            "Accept the loaner bottle from the Hyrule Castle Town Potion Shop as Child Link, scoop up a bug under nearby rocks, and finish the errand to keep the extra bottle."),
        new Item("up_bot2", "ranch", KIND_UPGRADE, ERA_CHILD, false, "Bottle #2: Super Cucco Game",
            "Lon Lon Ranch farmhouse — play Talon's timed Cucco-spotting challenge.",
            "After waking Talon at Hyrule Castle, pay 10 Rupees inside his ranch house and pick out all 3 Super Cuccos before time runs out to win a milk bottle."),
        new Item("up_bot3", "kakariko", KIND_UPGRADE, ERA_CHILD, false, "Bottle #3: Kakariko Cuccos",
            "Kakariko Village — return all 7 wandering Cuccos to the pen.",
            "Speak to the Cucco Lady in Kakariko and toss all 7 stray Cuccos around town (crates, high ledges, and behind the fence) back into her corral."),
        new Item("up_bot4", "lake", KIND_UPGRADE, ERA_CHILD, false, "Bottle #4: Sunken Letter",
            "Lake Hylia — dive near the Zora's Domain underwater shortcut.",
            "[Requires: Silver Scale] Dive down by the underwater tunnel to Zora's Domain in Lake Hylia to grab Princess Ruto's bottled letter, then show it to King Zora."),
        new Item("up_bot5", "field", KIND_UPGRADE, ERA_ADULT, false, "Bottle #5: Ghost Shop (5 Big Poes)",
            "Adult Hyrule Field — hunt 5 Big Poes on horseback for the Ghost Shop.",
            "[Requires: Epona, Fairy Bow] Ride Epona across Hyrule Field to shoot and bottle 5 Big Poes, then turn them in at the Ghost Shop inside the Castle Town gatehouse."),

        // 6 Great Fairy Fountains
        new Item("up_gf1", "trail", KIND_UPGRADE, ERA_BOTH, false, "Great Fairy: Din's Fire (25R)",
            "Death Mountain Trail summit — bomb the cracked wall near the Crater.",
            "[Requires: Zelda's Lullaby, Bombs, 25 Rupees] Blast the summit wall by the Crater path, play Zelda's Lullaby on the crest, and donate 25 Rupees for Din's Fire."),
        new Item("up_gf2", "castle", KIND_UPGRADE, ERA_CHILD, false, "Great Fairy: Magic Spin (50R)",
            "Hyrule Castle approach — look for a boulder sealing a dead-end crawlspace.",
            "[Requires: Zelda's Lullaby, Bombs, 50 Rupees] Follow the dead-end path near the Castle gate, bomb the boulder covering the crawlspace, play Zelda's Lullaby, and donate 50 Rupees."),
        new Item("up_gf3", "fountain", KIND_UPGRADE, ERA_BOTH, false, "Great Fairy: Farore's Wind (100R)",
            "Zora's Fountain southeast shore — bomb the fractured cliff beside the trees.",
            "[Requires: Zelda's Lullaby, Bombs, 100 Rupees] Wade to the southeast island of Zora's Fountain, blast the cracked rock wall, play Zelda's Lullaby inside, and donate 100 Rupees."),
        new Item("up_gf4", "crater", KIND_UPGRADE, ERA_BOTH, false, "Great Fairy: Double Magic (200R)",
            "Death Mountain Crater — smash the boulders guarding the side-ledge cave.",
            "[Requires: Zelda's Lullaby, Megaton Hammer, 200 Rupees] Crush the boulders sealing the Crater's Great Fairy cave, play Zelda's Lullaby, and donate 200 Rupees to double your magic meter."),
        new Item("up_gf5", "colossus", KIND_UPGRADE, ERA_BOTH, false, "Great Fairy: Nayru's Love (300R)",
            "Evil Desert Colossus east side — bomb the wall between two palm trees.",
            "[Requires: Zelda's Lullaby, Bombs, 300 Rupees] Blast the cracked cliff nestled between two palms on the east side of the Colossus, play Zelda's Lullaby, and donate 300 Rupees."),
        new Item("up_gf6", "castle", KIND_UPGRADE, ERA_ADULT, false, "Great Fairy: Double Defense (500R)",
            "Ganondorf's Castle exterior — haul aside the massive obsidian pillar.",
            "[Requires: Zelda's Lullaby, Golden Gauntlets, 500 Rupees] Lift the giant obsidian block outside Ganondorf's Castle to uncover the final fountain, play Zelda's Lullaby, and donate 500 Rupees."),

        // Capacity Upgrades
        new Item("up_wal1", "kakariko", KIND_UPGRADE, ERA_BOTH, false, "Adult's Wallet (500R)",
            "House of Skulltula — 10 Gold Skulltula milestone.",
            "[Requires: 10 Gold Skulltulas] Bring 10 Gold Skulltula tokens to the House of Skulltula in Kakariko Village to expand your wallet to 500 Rupees."),
        new Item("up_wal2", "kakariko", KIND_UPGRADE, ERA_BOTH, false, "Giant's Wallet (1,000R)",
            "House of Skulltula — 30 Gold Skulltula milestone.",
            "[Requires: 30 Gold Skulltulas] Return to the House of Skulltula with 30 tokens to expand your wallet to 1,000 Rupees."),
        new Item("up_bmb1", "goron", KIND_UPGRADE, ERA_BOTH, false, "Bigger Bomb Bag (30)",
            "Goron City 2nd tier — halt the giant rolling Goron with a timed blast.",
            "[Requires: Bombs] Drop a bomb in the path of the huge Goron rolling around Goron City's middle tunnel to stop him and earn the 30-Bomb Bag."),
        new Item("up_bmb2", "market", KIND_UPGRADE, ERA_CHILD, false, "Biggest Bomb Bag (40)",
            "Child Castle Town — win Bombchu Bowling when the Bomb Bag is the featured prize.",
            "[Requires: Bombs] Win a round at the Bombchu Bowling Alley while the 40-Bomb Bag is on display as the prize."),
        new Item("up_qvr1", "kakariko", KIND_UPGRADE, ERA_ADULT, false, "Bigger Quiver (40)",
            "Adult Kakariko — clear all 10 Rupee targets at the Shooting Gallery.",
            "[Requires: Fairy Bow] Hit every target without missing at Kakariko Village's Shooting Gallery to hold 40 arrows."),
        new Item("up_qvr2", "fortress", KIND_UPGRADE, ERA_ADULT, false, "Biggest Quiver (50)",
            "Gerudo Fortress archery course — top 1,500 points on horseback.",
            "[Requires: Epona, Fairy Bow] Score 1,500+ points at the Gerudo Horseback Archery range to expand your Quiver to 50 arrows."),
        new Item("up_bul1", "lost_woods", KIND_UPGRADE, ERA_CHILD, false, "Bigger Bullet Bag (40)",
            "Lost Woods right path — land three bullseyes in a row on the hanging target.",
            "[Requires: Fairy Slingshot] Take the right path from the Lost Woods entrance and score 100 three consecutive times on the suspended target."),
        new Item("up_bul2", "market", KIND_UPGRADE, ERA_CHILD, false, "Biggest Bullet Bag (50)",
            "Child Castle Town — ace all 10 targets at the Shooting Gallery.",
            "[Requires: Fairy Slingshot] Clear all 10 Rupee targets in one run at Hyrule Castle Town's Shooting Gallery to hold 50 Deku Seeds."),
        new Item("up_stk1", "lost_woods", KIND_UPGRADE, ERA_CHILD, false, "Deku Stick Bag (20)",
            "Lost Woods — drop into the grass below the Hyrule Field bridge.",
            "From the Lost Woods entrance go left twice, drop into the tall grass under the bridge, and buy the 20-Stick upgrade from the Business Scrub for 40 Rupees."),
        new Item("up_stk2", "lost_woods", KIND_UPGRADE, ERA_CHILD, false, "Deku Stick Bag (30 — Forest Stage)",
            "Lost Woods hidden Forest Stage — model the Skull Mask for the Scrubs.",
            "[Requires: Skull Mask] Drop into the hidden Forest Stage grotto near the Business Scrub meadow while wearing the Skull Mask to earn the 30-Stick upgrade."),
        new Item("up_nut1", "lost_woods", KIND_UPGRADE, ERA_CHILD, false, "Deku Nut Bag (30)",
            "Lost Woods near Sacred Grove — bomb a boulder to find a pair of Scrubs.",
            "[Requires: Bombs] Bomb the boulder near the Sacred Grove exit in Lost Woods, drop into the grotto, and buy the 30-Nut upgrade from the right-hand Scrub for 40 Rupees."),
        new Item("up_nut2", "lost_woods", KIND_UPGRADE, ERA_CHILD, false, "Deku Nut Bag (40 — Forest Stage)",
            "Lost Woods hidden Forest Stage — wear the Mask of Truth onstage.",
            "[Requires: Mask of Truth] Return to the Forest Stage grotto wearing the Mask of Truth to receive the 40-Nut capacity upgrade."),
        new Item("up_scl1", "domain", KIND_UPGRADE, ERA_CHILD, false, "Silver Scale",
            "Child Zora's Domain — win the waterfall Rupee-diving challenge.",
            "Pay 20 Rupees at the top of Zora's Domain waterfall and collect all 5 tossed Rupees from the basin before time expires."),
        new Item("up_scl2", "lake", KIND_UPGRADE, ERA_ADULT, false, "Golden Scale",
            "Adult Lake Hylia — reel in a 50 cm+ trophy fish at the Fishing Pond.",
            "Visit the Fishing Pond as Adult Link, hook a massive lunker near the sunken center log, and weigh it to win the Golden Scale."),

        // Gear, Magic Arrows & Trading
        new Item("up_gtun", "goron", KIND_UPGRADE, ERA_ADULT, false, "Goron Tunic",
            "Adult Goron City — stop the rolling young Goron with a bomb.",
            "[Requires: Bombs] Time a bomb to stop the rolling young Goron in Adult Goron City and speak to him for a free Goron Tunic (or buy one in the shop for 200R)."),
        new Item("up_ztun", "domain", KIND_UPGRADE, ERA_ADULT, false, "Zora Tunic",
            "Adult Zora's Domain — thaw King Zora with Blue Fire.",
            "[Requires: Blue Fire] Bring bottled Blue Fire from Ice Cavern to unfreeze King Zora for a free Zora Tunic (or purchase one for 300R)."),
        new Item("up_lens", "well", KIND_UPGRADE, ERA_CHILD, false, "Lens of Truth",
            "Bottom of the Well — drain Kakariko's well and defeat Dead Hand.",
            "[Requires: Song of Storms] Play Song of Storms in the Adult Windmill to drain the well, then descend as Child Link and beat Dead Hand for the Lens of Truth."),
        new Item("up_farr", "lake", KIND_UPGRADE, ERA_ADULT, false, "Fire Arrows",
            "Restored Lake Hylia — fire an arrow into the rising sun from the warp island.",
            "[Requires: Water Temple Cleared, Fairy Bow] Stand on the warp-pad stone at sunrise after clearing Water Temple, shoot the rising sun, and swim to the nearby island."),
        new Item("up_iarr", "fortress", KIND_UPGRADE, ERA_ADULT, false, "Ice Arrows",
            "Gerudo Fortress — clear the Gerudo Training Ground key gauntlet.",
            "[Requires: Gerudo Membership Card] Enter the Gerudo Training Ground (10R), gather Small Keys from the side trials, and unlock the central vault holding the Ice Arrows."),
        new Item("up_larr", "time_temple", KIND_UPGRADE, ERA_ADULT, false, "Light Arrows",
            "Temple of Time — return after claiming both Spirit and Shadow Medallions.",
            "[Requires: Spirit & Shadow Medallions] Step back into the Temple of Time after clearing both the Shadow and Spirit Temples to receive the Light Arrows."),
        new Item("up_bigg", "trail", KIND_UPGRADE, ERA_ADULT, false, "Biggoron's Sword (Trading Chain)",
            "Adult Kakariko — start the trading chain with the Cucco Lady (avoid warping on timed legs!).",
            "[Requires: Epona] Pocket Egg -> Pocket Cucco -> wake Talon -> Cojiro -> Odd Mushroom (timed, Lost Woods) -> Odd Poultice (Kakariko witch) -> Poacher's Saw -> Broken Sword (Gerudo carpenter) -> Prescription (Biggoron) -> Eyeball Frog (timed, King Zora) -> Eye Drops (timed, Lab) -> Claim Check -> wait 3 days."),
        new Item("up_mask", "market", KIND_UPGRADE, ERA_CHILD, false, "Mask of Truth Sequence",
            "Child Castle Town — lend and sell all 4 Happy Mask Shop masks in order.",
            "[Requires: Zelda's Letter] Sell Keaton Mask (Kakariko mountain gate guard), Skull Mask (Lost Woods Skull Kid), Spooky Mask (daytime Graveyard boy), and Bunny Hood (Hyrule Field Running Man) to unlock the Mask of Truth."),
    };

    static final Milestone[] SKULLTULA_MILESTONES = {
        new Milestone(10,  "Adult's Wallet (500R)"),
        new Milestone(20,  "Shard of Agony"),
        new Milestone(30,  "Giant's Wallet (1,000R)"),
        new Milestone(40,  "Bombchu Pack"),
        new Milestone(50,  "Piece of Heart"),
        new Milestone(100, "Huge Rupee (100%)"),
    };

    static final String[][] NOTE_TAGS = {
        {"bean",   "\uD83C\uDF31 Bean Planted"},
        {"grotto", "\uD83D\uDCA3 Grotto Checked"},
        {"hook",   "\u2693 Need Hookshot"},
        {"storms", "\u26C8 Need Song of Storms"},
        {"night",  "\u263D Revisit at Night"},
        {"fairy",  "\u2728 Fairy Found"},
        {"clear",  "\u2605 Area Cleared"},
    };

    /** Extracts "[Requires: ...]" tag if present at the start of an item's full field note. */
    static String extractRequires(Item it) {
        if (it == null || it.hint == null) return "";
        if (it.hint.startsWith("[Requires:")) {
            int end = it.hint.indexOf(']');
            if (end > 10) return it.hint.substring(10, end).trim();
        }
        return "";
    }

    /** Returns the full Alpine Field Note body without any leading "[Requires: ...]" prefix. */
    static String hintWithoutRequires(Item it) {
        if (it == null || it.hint == null) return "";
        if (it.hint.startsWith("[Requires:")) {
            int end = it.hint.indexOf(']');
            if (end > 0 && end + 1 < it.hint.length()) return it.hint.substring(end + 1).trim();
        }
        return it.hint;
    }

    /**
     * Spoiler-light Suggested Hint: returns the concise directional nudge written specifically
     * to point players toward the right spot without spoiling the exact puzzle solution.
     */
    static String shortHint(Item it) {
        if (it == null) return "";
        if (it.clue != null && !it.clue.isEmpty()) return it.clue;
        return hintWithoutRequires(it);
    }

    private CompanionData() {}
}
