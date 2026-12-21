#include "parser.h"

/* Parse one expression from text; returns bytes consumed or -1. */
int parse_expression(const char *text, int length);
int parse_number(const char *text, int length);
void parse_reset(void);

#endif
