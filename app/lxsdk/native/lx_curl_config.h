#ifndef LX_CURL_CONFIG_H
#define LX_CURL_CONFIG_H

#include <stdio.h>

/* Writes the curl config for url to out: only http and https are allowed, also after a redirect, then the line `url = "..."`, and
 * `output = "..."` for the file it goes to, if one is given. A quote, a backslash or a line break in either is escaped, so curl reads back
 * exactly that text and nothing in it can end the value or start another option. An empty address and one that starts with @ are no web
 * addresses to curl, and are left out. Returns 0, or -1 when a write failed. */
int lx_curl_config(FILE *out, const char *url, const char *file);

#endif
