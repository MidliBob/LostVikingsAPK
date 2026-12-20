// invariants.cpp — the mirror's own invariants: what must hold of the shadow DS whatever the original does — the
// object table's bounds and sub-sprite ranges, the VGA page roles, the objects' references to each other. Every
// build runs them at the end of a frame and of the init path's full frame (debug/watch.cpp); a violation prints its
// first lines. Test mode's judge counts their runs (verify/judge.h — an empty call in the game).
#include <cstdint>
#include <cstdio>
#include "debug/probes.h"
#include "v2_ds_layout.h"
#include "v2_gamestate.h"
#include "verify/judge.h"

// #5: Object table consistency check
void v2_vm_verify_object_consistency(uint8_t* shadow) {
    v2_judge_add(V2_JS_OBJECTS);
    static int obj_err = 0;
    uint16_t table_end = v2gs(shadow).obj_count();
    for (uint16_t si = 0; (int16_t)si < (int16_t)table_end && obj_err < 20; si += 2) {
        if (*(uint16_t*)(shadow + si + OBJ_CODE_SEG) == 0) continue;
        // Bounds check: X_start <= X_end, Y_start <= Y_end
        int16_t x_start = (int16_t)*(uint16_t*)(shadow + si + OBJ_BBOX_X0);
        int16_t x_end = (int16_t)*(uint16_t*)(shadow + si + OBJ_BBOX_X1);
        int16_t y_start = (int16_t)*(uint16_t*)(shadow + si + OBJ_BBOX_Y0);
        int16_t y_end = (int16_t)*(uint16_t*)(shadow + si + OBJ_BBOX_Y1);
        if (x_start > x_end && obj_err < 20) {
            printf("V2-OBJ: obj=%d X bounds inverted: start=%d end=%d\n", si, x_start, x_end);
            obj_err++;
        }
        if (y_start > y_end && obj_err < 20) {
            printf("V2-OBJ: obj=%d Y bounds inverted: start=%d end=%d\n", si, y_start, y_end);
            obj_err++;
        }
        // Sub-sprite range check
        uint16_t ss_count = *(uint16_t*)(shadow + si + OBJ_SUB_COUNT);
        if (ss_count > 0) {
            uint16_t ss_start = *(uint16_t*)(shadow + si + OBJ_SUB_SLOT);
            uint16_t ss_end = *(uint16_t*)(shadow + si + OBJ_SUB_END);
            if (ss_start >= 0x100 || ss_end > 0x100 || ss_start >= ss_end) {
                if (obj_err < 20) {
                    printf("V2-OBJ: obj=%d sub-sprite range invalid: start=0x%X end=0x%X count=%d\n",
                           si, ss_start, ss_end, ss_count);
                    obj_err++;
                }
            }
        }
    }
}

// #6: VGA page state consistency
void v2_vm_verify_page_state(uint8_t* shadow) {
    v2_judge_add(V2_JS_OBJECTS);
    uint16_t p1 = v2gs(shadow).page_shown();
    uint16_t p2 = v2gs(shadow).page_bg();
    static int page_err = 0;
    if (p1 != 0 && p1 != 0x34 && p1 != 0x68 && page_err < 5) {
        printf("V2-PAGE: ds:DS_PAGE_SHOWN = 0x%04X (expected 0/0x34/0x68)\n", p1);
        page_err++;
    }
    if (p2 != 0 && p2 != 0x34 && p2 != 0x68 && page_err < 5) {
        printf("V2-PAGE: ds:DS_PAGE_BG = 0x%04X (expected 0/0x34/0x68)\n", p2);
        page_err++;
    }
}

// #9: Object cross-reference verify — parent/linked object pointers valid
void v2_vm_verify_object_refs(uint8_t* shadow) {
    v2_judge_add(V2_JS_OBJECTS);
    static int ref_err = 0;
    uint16_t table_end = v2gs(shadow).obj_count();
    for (uint16_t si = 0; (int16_t)si < (int16_t)table_end && ref_err < 10; si += 2) {
        if (*(uint16_t*)(shadow + si + OBJ_CODE_SEG) == 0) continue;
        // Check linked object (0x1995)
        uint16_t linked = *(uint16_t*)(shadow + si + OBJ_PARTNER);
        if (linked != 0 && linked < table_end) {
            if (*(uint16_t*)(shadow + linked + OBJ_CODE_SEG) == 0 && ref_err < 10) {
                printf("V2-REF: obj=%d linked=0x%04X points to dead object\n", si, linked);
                ref_err++;
            }
        }
        // Check parent (0x1805)
        uint16_t parent = *(uint16_t*)(shadow + si + OBJ_PARENT);
        if (parent != 0xFFFF && parent < table_end && parent != si) {
            if (*(uint16_t*)(shadow + parent + OBJ_CODE_SEG) == 0 && ref_err < 10) {
                printf("V2-REF: obj=%d parent=0x%04X points to dead object\n", si, parent);
                ref_err++;
            }
        }
    }
}
