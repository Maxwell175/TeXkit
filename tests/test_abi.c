/* test_abi.c - ABI invariants: version negotiation, enum widths, status model,
 * and a zero-wiring run (a trivial job runs to completion, never a crash). */
#include "texkit/texkit_engine.h"
#include "test_util.h"
#include <string.h>

int main(void) {
    /* ---- version negotiation ---- */
    CHECK_EQ_INT(texkit_abi_version(), TEXKIT_VERSION);
    CHECK_EQ_INT(texkit_abi_check(TEXKIT_VERSION), TEXKIT_OK);
    CHECK_EQ_INT(texkit_abi_check(TEXKIT_VERSION_ENCODE(TEXKIT_VERSION_MAJOR + 1, 0, 0)),
                 TEXKIT_ERR_ABI_VERSION);
    /* a newer-minor caller cannot be served by this (older) library */
    CHECK_EQ_INT(texkit_abi_check(TEXKIT_VERSION_ENCODE(TEXKIT_VERSION_MAJOR,
                                                        TEXKIT_VERSION_MINOR + 1, 0)),
                 TEXKIT_ERR_ABI_VERSION);

    /* ---- enum widths pinned to 4 bytes (part of the ABI) ---- */
    CHECK_EQ_INT(sizeof(texkit_status), 4);
    CHECK_EQ_INT(sizeof(texkit_kind), 4);
    CHECK_EQ_INT(sizeof(texkit_seam), 4);
    CHECK_EQ_INT(sizeof(texkit_node_kind), 4);
    CHECK_EQ_INT(sizeof(texkit_draw_flow), 4);
    CHECK_EQ_INT(sizeof(texkit_interaction), 4);

    /* ---- status model: bands + predicates + names ---- */
    CHECK(texkit_status_is_ok(TEXKIT_OK));
    CHECK(!texkit_status_is_error(TEXKIT_OK));
    CHECK(texkit_status_is_control(TEXKIT_NOT_FOUND));
    CHECK(texkit_status_is_control(TEXKIT_ABORTED));
    CHECK(!texkit_status_is_error(TEXKIT_NOT_FOUND));
    CHECK(texkit_status_is_error(TEXKIT_ERR_IO));
    CHECK(texkit_status_is_error(TEXKIT_ERR_TEX_FATAL));
    CHECK(strcmp(texkit_status_name(TEXKIT_ERR_INPUT), "TEXKIT_ERR_INPUT") == 0);
    CHECK(texkit_status_name((texkit_status)123456) != NULL);

    /* ---- bad-arg create ---- */
    {
        const texkit_error *err = NULL;
        texkit_engine *bad = texkit_create(NULL, &err);
        CHECK(bad == NULL);
        CHECK(err != NULL);
        if (err) {
            CHECK_EQ_INT(err->status, TEXKIT_ERR_INVALID_ARGUMENT);
            CHECK(err->message != NULL);
            texkit_error_free(err);
        }
    }

    /* ---- a minimal, self-contained job runs to completion via the mem seam ----
     * (The real engine fatals on an EMPTY run, so we feed it the smallest valid
     * job -- \end with no shipout -- served from memory. Still proves the boundary
     * wires up and a clean job returns OK without a crash.) */
    {
        texkit_std_mem *mem;
        texkit_io_provider io = texkit_test_io(&mem, TEXKIT_TEST_JOB_END);
        texkit_config cfg;
        texkit_run_options opt;
        const texkit_error *err = NULL;
        texkit_engine *e;

        TEXKIT_INIT_STRUCT(cfg);   /* struct_size+version stamped; all seams NULL */
        cfg.io = &io;
        e = texkit_create(&cfg, &err);
        CHECK(e != NULL);
        CHECK(err == NULL);

        texkit_test_opts(&opt);

        CHECK_EQ_INT(texkit_run(e, &opt), TEXKIT_OK);   /* completes, no crash */
        CHECK(texkit_engine_last_error(e) == NULL);
        CHECK(texkit_engine_userdata(e) == NULL);

        texkit_destroy(e);
        texkit_std_mem_free(mem);
    }

    /* destroy(NULL) is a no-op */
    texkit_destroy(NULL);

    return TEST_REPORT("abi");
}
