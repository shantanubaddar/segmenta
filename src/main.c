#include "segmenta.h"

#include <stdio.h>
#include <string.h>

static void print_usage(void) {
    puts("segmenta - lightweight codebase index cards for C, Rust, and Seacount\n"
         "\n"
         "Usage:\n"
         "  segmenta initialise                              Initialise segmenta_contents/ and directory.sgm\n"
         "  segmenta list                                    Print directory.sgm\n"
         "  segmenta annotate [<project>|<file>] [--all]     Generate/update .sgm cards (preserves notes)\n"
         "  segmenta <file> describe                         Print the .sgm card for <file>\n"
         "  segmenta describe [--read] <file>                Print the .sgm card for <file>\n"
         "  segmenta describe --write <file> \"<desc>\"        Set file-level description\n"
         "  segmenta describe --write <file> <sym> \"<desc>\"  Set function/struct description\n"
         "  segmenta find <symbol>                           List every file defining <symbol>\n"
         "  segmenta status                                  Show fresh, stale, and missing .sgm cards");
}

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage();
        return 1;
    }

    const char *cmd = argv[1];

    if (strcmp(cmd, "-h") == 0 || strcmp(cmd, "--help") == 0 || strcmp(cmd, "help") == 0) {
        print_usage();
        return 0;
    }

    if (strcmp(cmd, "initialise") == 0 || strcmp(cmd, "init") == 0) {
        if (argc > 2) {
            fprintf(stderr, "Usage: segmenta initialise\n");
            return 1;
        }
        return cmd_initialise();
    }

    if (strcmp(cmd, "list") == 0) {
        if (argc > 2) {
            fprintf(stderr, "Usage: segmenta list\n");
            return 1;
        }
        return cmd_list();
    }

    if (strcmp(cmd, "status") == 0) {
        if (argc > 2) {
            fprintf(stderr, "Usage: segmenta status\n");
            return 1;
        }
        return cmd_status();
    }

    if (strcmp(cmd, "annotate") == 0) {
        const char *target = NULL;
        bool force_all = false;
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "--all") == 0 || strcmp(argv[i], "--force") == 0) {
                force_all = true;
            } else if (argv[i][0] == '-') {
                fprintf(stderr, "segmenta: unknown option '%s'. Run `segmenta --help`.\n", argv[i]);
                return 1;
            } else if (!target) {
                target = argv[i];
            } else {
                fprintf(stderr, "segmenta: unexpected extra argument '%s'.\n"
                                "Usage: segmenta annotate [<project>|<file>] [--all]\n", argv[i]);
                return 1;
            }
        }
        return cmd_annotate(target, force_all);
    }

    if (strcmp(cmd, "find") == 0) {
        if (argc != 3) {
            fprintf(stderr, "Usage: segmenta find <symbol>\n");
            return 1;
        }
        return cmd_find(argv[2]);
    }

    if (strcmp(cmd, "describe") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Usage: segmenta describe [--read] <file>\n"
                            "       segmenta describe --write <file> [symbol] \"<description>\"\n");
            return 1;
        }
        if (strcmp(argv[2], "--write") == 0) {
            if (argc == 5) {
                return cmd_describe_write(argv[3], NULL, argv[4]);
            }
            if (argc == 6) {
                return cmd_describe_write(argv[3], argv[4], argv[5]);
            }
            fprintf(stderr, "Usage: segmenta describe --write <file> [symbol] \"<description>\"\n");
            return 1;
        }
        if (strcmp(argv[2], "--read") == 0) {
            if (argc != 4) {
                fprintf(stderr, "Usage: segmenta describe --read <file>\n");
                return 1;
            }
            return cmd_describe_read(argv[3]);
        }
        if (argv[2][0] == '-') {
            fprintf(stderr, "segmenta: unknown option '%s'. Run `segmenta --help`.\n", argv[2]);
            return 1;
        }
        if (argc != 3) {
            fprintf(stderr, "Usage: segmenta describe [--read] <file>\n");
            return 1;
        }
        return cmd_describe_read(argv[2]);
    }

    /* Support `segmenta <file> describe` */
    if (argc == 3 && strcmp(argv[2], "describe") == 0) {
        return cmd_describe_read(argv[1]);
    }

    fprintf(stderr, "segmenta: unknown command '%s'. Run `segmenta --help`.\n", cmd);
    return 1;
}
