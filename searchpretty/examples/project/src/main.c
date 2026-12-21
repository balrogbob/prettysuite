#include "parser.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    const char *input = argc > 1 ? argv[1] : "42 + 7";
    int value = parse_expression(input, (int)strlen(input));
    if (value < 0) {
        fprintf(stderr, "cannot parse: %s\n", input);
        return 1;
    }
    printf("parse result: %d\n", value);
    return 0;
}
