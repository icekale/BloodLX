/* curl_config_tool: prints the curl config lines for the URL in its argument and the file it goes to, for curl_config_check.sh.
 *   curl_config_tool URL [FILE] */
#include "../native/lx_curl_config.h"

#include <stdio.h>

int main(int argc, char **argv) {
    if (argc != 2 && argc != 3) {
        fprintf(stderr, "usage: curl_config_tool URL [FILE]\n");
        return 2;
    }
    return lx_curl_config(stdout, argv[1], argc == 3 ? argv[2] : NULL) == 0 ? 0 : 1;
}
