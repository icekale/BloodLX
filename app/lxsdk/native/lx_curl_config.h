#ifndef LX_CURL_CONFIG_H
#define LX_CURL_CONFIG_H

#include <stdio.h>

/* Writes the curl config line `url = "..."` for url to out. A quote, a backslash or a line break in the URL is escaped, so curl reads
 * back exactly url and nothing in it can end the value or start another option. Returns 0, or -1 when a write failed. */
int lx_curl_config(FILE *out, const char *url);

#endif
