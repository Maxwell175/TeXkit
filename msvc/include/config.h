/* Minimal <config.h> for kpathsea's bundled GNU getopt under MSVC (MSVC's CRT
   has no getopt_long_only, so we compile kpathsea's). Only getopt.c/getopt1.c
   include a bare <config.h>. */
#ifndef TK_GETOPT_CONFIG_H
#define TK_GETOPT_CONFIG_H
#define HAVE_STRING_H 1
#endif
