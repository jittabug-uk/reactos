/* GNU dlltool emits delay-load IAT entries into .idata$5.  On AMD64,
 * GNU ld makes the regular .idata section read-only, but the delay helper
 * must update these entries on the first call.  Keep the normal imports
 * protected and collect only the delayed import-library entries in a
 * writable, non-executable section.  SORT matches the default PE linker's
 * ordering of archive members, keeping each IAT paired with its INT.
 */
SECTIONS
{
    .didat BLOCK(__section_alignment__) :
    {
        SORT(*_delayed.a:*)(.idata$5)
    }
}
INSERT BEFORE .idata;
