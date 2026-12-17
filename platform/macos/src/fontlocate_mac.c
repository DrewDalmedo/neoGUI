/* macOS: the folder scan finds fonts for now. CoreText lookup is still to
   come; it needs CoreText linked, which a sadl build cannot ask for yet. */
#include "fontlocate.h"

bool fontlocate_os_find(const char *family, bool bold, bool italic, FontLocation *out)
{
    (void)family;
    (void)bold;
    (void)italic;
    (void)out;
    return false;
}

bool fontlocate_os_fallback(uint32_t cp, bool bold, bool italic, bool color, FontLocation *out)
{
    (void)cp;
    (void)bold;
    (void)italic;
    (void)color;
    (void)out;
    return false;
}

void fontlocate_os_shutdown(void)
{
}
