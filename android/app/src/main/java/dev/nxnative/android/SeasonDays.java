package dev.nxnative.android;

import java.time.LocalDate;

/** When Alpine's Christmas look is on (Season). No Android classes: StepsJvmTest runs it */
final class SeasonDays {
    private SeasonDays() {}

    /** The choice's places (arr_christmas): from 1 December to 1 January, always, never */
    static final int AUTO = 0, ALWAYS = 1, NEVER = 2;

    static boolean wanted(int choice, LocalDate d) { return choice == ALWAYS || choice == AUTO && (d.getMonthValue() == 12 || d.getMonthValue() == 1 && d.getDayOfMonth() == 1); }
    /** The days Home says Merry Christmas */
    static boolean christmas(LocalDate d) { return d.getMonthValue() == 12 && d.getDayOfMonth() >= 24 && d.getDayOfMonth() <= 26; }
}
