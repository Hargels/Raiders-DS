// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.util.HashMap;
import java.util.Map;

/** Which picture belongs to which of ELDEN RING's items, as the running game's own tables say (Native.eldItems writes them down once). No Android in here (EldenItemsJvmTest) */
final class EldenItems {
    /** kind: g goods, w weapons, t talismans, p armour, a ashes of war. more: of a weapon, which stones strengthen it (0 smithing stones, 2200 somber ones); of a good, what sort it is */
    static final class Item { final int icon, sort, group, more; Item(int icon, int sort, int group, int more) { this.icon = icon; this.sort = sort; this.group = group; this.more = more; } }
    private final Map<Character, Map<Integer, Item>> all = new HashMap<>(); int size;

    static EldenItems of(String tsv) {
        EldenItems x = new EldenItems();
        for (String l : tsv.split("\n")) {
            String[] f = l.split("\t"); if (f.length != 6 || f[0].length() != 1) continue;
            try { x.all.computeIfAbsent(f[0].charAt(0), k -> new HashMap<>()).put(Integer.parseInt(f[1]), new Item(Integer.parseInt(f[2]), Integer.parseInt(f[3]), Integer.parseInt(f[4]), Integer.parseInt(f[5]))); x.size++; } catch (NumberFormatException ignored) {}
        }
        return x;
    }
    /** A weapon's row is the one of its make (affinity) and, where that has none, of the weapon itself */
    Item get(char kind, int id) {
        Map<Integer, Item> m = all.get(kind); if (m == null) return null;
        Item i = m.get(id); if (i == null && kind == 'w') { i = m.get(id / 100 * 100); if (i == null) i = m.get(id / 10000 * 10000); }
        return i;
    }
    static String picture(int icon) { return String.format(java.util.Locale.US, "MENU_ItemIcon_%05d.png", icon); }
}
