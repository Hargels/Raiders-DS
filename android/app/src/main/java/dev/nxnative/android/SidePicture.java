package dev.nxnative.android;

import java.io.File;

/**
 * A picture the player already keeps for a game whose package has no icon: one of the same name beside the file (Game.nup, Game.png), or the one ES-DE downloaded for it
 * (ES-DE/downloaded_media/&lt;system&gt;/covers and its other kinds, named as the file). Only looked up, never copied or changed. No Android classes: the JVM test runs it
 */
final class SidePicture {
    private SidePicture() {}

    private static final String[] TYPES = {".png", ".jpg", ".jpeg", ".webp"}, KINDS = {"covers", "titlescreens", "screenshots", "miximages"};

    static File find(File game) {
        if (game == null || game.getParentFile() == null) return null;
        String n = game.getName();
        int dot = n.lastIndexOf('.');
        String base = game.isDirectory() || dot <= 0 ? n : n.substring(0, dot);
        File dir = game.getParentFile(), f = in(dir, base);
        if (f != null) return f;
        String system = dir.getName();
        for (File up = dir.getParentFile(); up != null; up = up.getParentFile()) {   // the storage that holds both the ROMs folder and ES-DE
            File media = new File(up, "ES-DE/downloaded_media");
            if (!media.isDirectory()) continue;
            for (String sys : new String[] {system, "switch2", "switch"})
                for (String k : KINDS) if ((f = in(new File(media, sys + "/" + k), base)) != null) return f;
            return null;
        }
        return null;
    }

    private static File in(File dir, String base) {
        for (String t : TYPES) { File f = new File(dir, base + t); if (f.isFile() && f.length() > 0) return f; }
        return null;
    }
}
