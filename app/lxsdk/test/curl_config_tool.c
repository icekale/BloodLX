/* curl_config_tool: prints the curl config line for the URL in its argument, for curl_config_check.sh.
 *   curl_config_tool URL */
#include "../native/lx_curl_config.h"

#include <stdio.h>

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: curl_config_tool URL\n");
        return 2;
    }
    return lx_curl_config(stdout, argv[1]) == 0 ? 0 : 1;
}
