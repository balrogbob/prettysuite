#include <string.h>

/* Return 1 for --parse, 0 otherwise. */
int parse_flag(const char *arg)
{
    return arg && strcmp(arg, "--parse") == 0;
}
