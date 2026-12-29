package dev.nxnative.android;

import java.util.List;

/** Where Ocarina of Time's floors are looked for (OotMaps) on the JVM; run by dm/tools/tests/test_android_oot_look.py. Prints "ok &lt;n&gt;" */
public final class OotMapsJvmTest {
    private static int n;
    static void same(Object want, Object got) { if (!String.valueOf(want).equals(String.valueOf(got))) throw new AssertionError("wanted " + want + ", got " + got); n++; }
    private static final String D = "UI/CustomTex/Map/Dungeon/", E = ".bntx.zs";

    /** The first of a floor's paths that the game has */
    static String found(List<String> l, String... has) { for (String p : l) for (String h : has) if (p.equals(D + h + E)) return h; return null; }

    public static void main(String[] a) {
        same(D + "SpiritTemple", OotMaps.dungeon(D + "SpiritTemple_State01_All" + E)); same(D + "InsideTheDekuTree", OotMaps.dungeon(D + "InsideTheDekuTree_All" + E));
        same(null, OotMaps.dungeon("UI/CustomTex/Map/Field/HyruleField_Child_00" + E)); same(null, OotMaps.dungeon(D + "ForestTemple_1F_Main" + E)); same(null, OotMaps.dungeon(null));
        String w = D + "WaterTemple", f = D + "ForestTemple"; String[] water = {"WaterTemple_1F_Lv1_State00_Main", "WaterTemple_1F_Lv1_State01_Main", "WaterTemple_1F_Lv2_State00_Main", "WaterTemple_1F_Lv2_State01_Main", "WaterTemple_3F_Lv1_Main", "WaterTemple_3F_Lv2_Main"};
        same("ForestTemple_1F_Main", found(OotMaps.floor(f, "1F", null, "Main"), "ForestTemple_1F_Main")); same("ForestTemple_2F_State00_Main", found(OotMaps.floor(f, "2F", null, "Main"), "ForestTemple_2F_State01_Main", "ForestTemple_2F_State00_Main"));
        same("ForestTemple_2F_State03_Main", found(OotMaps.floor(f, "2F", f + "_2F_State03_Main" + E, "Main"), "ForestTemple_2F_State00_Main", "ForestTemple_2F_State03_Main"));
        same("ForestTemple_2F_State00_Main", found(OotMaps.floor(f, "2F", f + "_3F_State03_Main" + E, "Main"), "ForestTemple_2F_State00_Main", "ForestTemple_2F_State03_Main"));   // (another floor's state says nothing about this one)
        same("ForestTemple_2F_Back", found(OotMaps.floor(f, "2F", f + "_2F_State03_Main" + E, "Back"), "ForestTemple_2F_Back"));
        same("WaterTemple_1F_Lv1_State00_Main", found(OotMaps.floor(w, "1F", null, "Main"), water)); same("WaterTemple_1F_Lv2_State01_Main", found(OotMaps.floor(w, "1F", w + "_1F_Lv2_State01_Main" + E, "Main"), water));
        same("WaterTemple_3F_Lv2_Main", found(OotMaps.floor(w, "3F", w + "_1F_Lv2_State01_Main" + E, "Main"), water));   // (the water stands the same on every floor)
        same("WaterTemple_3F_Lv1_Main", found(OotMaps.floor(w, "3F", f + "_1F_Lv2_Main" + E, "Main"), water));
        same("_Lv2_State01", OotMaps.variant(w, "1F", w + "_1F_Lv2_State01_Main" + E)); same("_Lv2", OotMaps.variant(w, "3F", w + "_1F_Lv2_State01_Main" + E)); same("", OotMaps.variant(w, "3F", null)); same("", OotMaps.variant(w, "3F", f + "_3F_State01_Main" + E));
        System.out.println("ok " + n);
    }
}
