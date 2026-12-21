#include "parser.h"
#include <ctype.h>
#include <string.h>

static const char *cursor;
static const char *limit;

void parse_reset(void)
{
    cursor = NULL;
    limit = NULL;
}

static int skip_space(void)
{
    while (cursor < limit && isspace((unsigned char)*cursor))
        cursor++;
    return cursor < limit;
}

int parse_number(const char *text, int length)
{
    cursor = text;
    limit = text + length;
    skip_space();
    int start = 0;
    while (cursor < limit && isdigit((unsigned char)*cursor)) {
        start = start * 10 + (*cursor - '0');
        cursor++;
    }
    return start;
}

int parse_expression(const char *text, int length)
{
    if (!text || length <= 0)
        return -1;
    parse_reset();
    return parse_number(text, length);
}
