/* consumer.c - smoke test for the installed TeXkit SDK. Drives a real engine
 * run entirely from memory (the texkit-std in-memory provider), proving that
 * find_package(TeXkit) wired up the headers, the texkit archives, and the whole
 * static XeTeX engine link line. A virgin -ini run ships no pages but exercises
 * create -> run -> destroy through the real engine, so a broken link or a
 * missing engine object fails here at link or run time. */
#include "texkit/texkit_engine.h"
#include "texkit/texkit_std.h"
#include <stdio.h>
#include <string.h>

int main(void) {
    /* A self-contained virgin -ini job: \end is an engine primitive that ships
     * no pages and returns cleanly, so no format/fonts/filesystem are needed --
     * enough to prove create -> run -> destroy through the linked engine. */
    const char *src = "\\end\n";

    texkit_std_mem *mem = texkit_std_mem_new();
    if (!mem) { fprintf(stderr, "consumer: out of memory\n"); return 1; }

    texkit_std_mem_add_input(mem, "doc.tex", TEXKIT_KIND_TEX, src, strlen(src));
    texkit_io_provider io  = texkit_std_mem_provider(mem);
    texkit_log_sink    log = texkit_std_log_stdio();

    texkit_config cfg;
    TEXKIT_INIT_STRUCT(cfg);
    cfg.io  = &io;
    cfg.log = &log;

    texkit_engine *e = texkit_create(&cfg, NULL);
    if (!e) { fprintf(stderr, "consumer: create failed\n"); texkit_std_mem_free(mem); return 1; }

    texkit_run_options opt;
    TEXKIT_INIT_STRUCT(opt);
    opt.input_name.data = (const unsigned char *)"doc.tex";
    opt.input_name.len  = 7;
    opt.job_name.data   = (const unsigned char *)"doc";
    opt.job_name.len    = 3;
    opt.interaction     = TEXKIT_INTERACTION_NONSTOP;

    int rc = texkit_run(e, &opt);
    if (rc != TEXKIT_OK) {
        const texkit_error *err = texkit_engine_last_error(e);
        fprintf(stderr, "consumer: run failed: %s\n",
                err && err->message ? err->message : "?");
        texkit_destroy(e); texkit_std_mem_free(mem); return 1;
    }

    texkit_destroy(e);
    texkit_std_mem_free(mem);
    printf("consumer: TeXkit SDK linked and ran the real engine OK\n");
    return 0;
}
