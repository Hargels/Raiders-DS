package dev.nxnative.android;

/**
 * A setting changed on its own row, without a list over the page (Ui.Setting.steps, Ui.Step): which choice comes next, and how a value's words are split into the few that
 * stand between the two arrows and the rest, which stays under the setting's name. No Android classes: StepsJvmTest runs it
 */
final class Steps {
    private Steps() {}

    /**
     * A value in two parts: the choice itself, short enough for between the arrows ("Fit", "720p Fast", "Auto"), and what the text adds to it ("Keep aspect", "Window 1280x720 · …",
     * "Hidden while a controller is connected"), "" when it adds nothing. asIn: the words before a value that follows Settings ("As in Settings: "); they move to the second part
     */
    static String[] parts(String value, String asIn) {
        String s = value == null ? "" : value.trim(), from = "";
        if (asIn != null && !asIn.trim().isEmpty() && s.startsWith(asIn.trim())) {
            from = asIn.trim().replaceFirst("[:\uFF1A]$", "").trim();
            s = s.substring(asIn.trim().length()).trim();
        }
        int cut = -1, skip = 0;
        for (String m : new String[] {"\n", " (", " \u00b7 ", ": ", ". ", "\uFF08", "\uFF1A"}) {
            int i = s.indexOf(m);
            if (i > 0 && (cut < 0 || i < cut)) { cut = i; skip = m.length(); }
        }
        String head = cut < 0 ? s : s.substring(0, cut).trim(), rest = "";
        if (cut >= 0) {
            boolean paren = s.charAt(cut + skip - 1) == '(' || s.charAt(cut + skip - 1) == '\uFF08';
            rest = s.substring(cut + skip).trim();
            if (paren && (rest.endsWith(")") || rest.endsWith("\uFF09"))) rest = rest.substring(0, rest.length() - 1).trim();
            else if (paren) rest = rest.replaceFirst("[)\uFF09]", "");
            if (!rest.isEmpty()) rest = rest.substring(0, 1).toUpperCase(java.util.Locale.ROOT) + rest.substring(1);
        }
        return new String[] {head, from.isEmpty() ? rest : rest.isEmpty() ? from : from + " \u00b7 " + rest};
    }

    static String head(String value) { return parts(value, null)[0]; }

    /** What a first choice that stands for another value names: "Default (Settings: Fit (keep aspect))" → "Fit (keep aspect)", "Recommended (720p)" → "720p"; null without one */
    static String stands(String label) {
        int a = label.indexOf('('), b = label.lastIndexOf(')');
        if (a < 0) { a = label.indexOf('\uFF08'); b = label.lastIndexOf('\uFF09'); }
        if (a < 0 || b <= a) return null;
        String in = label.substring(a + 1, b).trim();
        int c = in.indexOf(": ");
        if (c < 0) c = in.indexOf('\uFF1A');
        return c < 0 ? in : in.substring(c + 1).trim();
    }

    /** A choice that opens something else (a picker, a dialog) is left to the list */
    static boolean opens(String label) { return label.endsWith("\u2026") || label.endsWith("..."); }

    /** Whether the choices from the first on are percentages */
    static boolean scale(String[] names, int first) {
        for (int k = first; k < names.length; k++) if (!names[k].trim().matches("\\d+\\s?%")) return false;
        return names.length - first > 1;
    }

    /**
     * The choice after cur in a direction, round at the ends; -1 when there is no other. follows: the first choice only stands for one of the others (Default, Recommended): the arrows
     * then go through the others alone, from the one it stands for, and land on it where that one is reached, so a game goes back to following Settings by itself.
     * A scale (Picture size, 100 % to 50 %) stops at its ends: round it, one tap before 100 % made the game's picture half as large (a player's report, 2026-12-25, 2.0.786)
     */
    static int next(String[] names, int cur, int d, boolean follows) {
        int n = names.length, first = follows ? 1 : 0;
        String meant = follows ? stands(names[0]) : null;
        if (meant != null) meant = head(meant);
        int at = cur;
        if (follows && cur <= 0) {
            at = -1;
            for (int k = 1; k < n && meant != null; k++) if (head(names[k]).equals(meant)) { at = k; break; }
            if (at < 0) at = d > 0 ? 0 : 1;
        }
        int start = at;
        boolean scale = scale(names, first);
        for (int k = 0; k < n; k++) {
            at += d;
            if (scale && (at >= n || at < first)) return -1;
            if (at >= n) at = first;
            if (at < first) at = n - 1;
            if (at == start) return -1;
            if (opens(names[at])) continue;
            return meant != null && head(names[at]).equals(meant) ? 0 : at;
        }
        return -1;
    }
}
