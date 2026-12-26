// v2_obj_view.h — object-slot views over the flat shadow DS (phase B).
//
// Two backends, one vocabulary:
//   ObjMem — raw uint8_t* DS (phase functions, unit runners), or the image
//            of a GameState. Reads/writes go straight to the byte array,
//            exactly like the `s + COL` forms it replaces.
//   ObjView — ObjMem's reads alone, of a state that is not to be changed
//            (`const GameState&`: a render pass's state, the presenter's
//            snapshot).
//   ObjRef — V2VM-backed (opcode handlers). Reads/writes go through
//            vm.ds_read/ds_write so every existing diagnostic trap
//            (V2-DS302, PWWRITE, 0x117C window, ...) keeps firing.
//
// Views carry {base, slot}; slot is the object column index (obj = slot
// value used by the orig: even 0..0x26 for main slots, sub-sprite slots
// above). Memory layout is untouched — this is naming/roles only.

#ifndef V2_OBJ_VIEW_H
#define V2_OBJ_VIEW_H

#include <cstdint>
#include "engine/words.h"
#include "v2_ds_layout.h"
#include "v2_gamestate.h"   // stage-4 II.c: evac mirror on the raw write path

// stage-4 II.c: byte write into an object column with the evac mirror.
static inline void v2_objmem_w8(uint8_t* s, uint16_t addr, uint8_t v) {
    v2_gs_evac_mirror_b(s, addr, v);
    s[addr] = v;
}

// An object's columns by name — the accessors of the views, written once. A view gives the two accesses of a
// column, u16(col) and w16(col, v); the lists below are expanded inside each: the reads in every view, the two
// named stores in the views that store. The views are built as `ObjMem{s, slot}` — `ObjMem{g, slot}` of a
// GameState — `ObjView{g, slot}` of a state that is only read, and `ObjRef{vm, slot}`.
#define V2_OBJ_COLUMNS_READ \
    int16_t  i16(uint16_t col) const { return (int16_t)u16(col); } \
    \
    uint16_t flags()      const { return u16(OBJ_FLAGS); } \
    uint16_t code_seg()   const { return u16(OBJ_CODE_SEG); } \
    uint16_t pc()         const { return u16(OBJ_PC); } \
    int16_t  world_x()    const { return i16(OBJ_WORLD_X); } \
    int16_t  world_y()    const { return i16(OBJ_WORLD_Y); } \
    int16_t  y_prev()     const { return i16(OBJ_Y_PREV); } \
    int16_t  vel_x()      const { return i16(OBJ_VEL_X); } \
    int16_t  vel_y()      const { return i16(OBJ_VEL_Y); } \
    uint16_t anim_idx()   const { return u16(OBJ_ANIM_IDX); } \
    int16_t  bbox_x0()    const { return i16(OBJ_BBOX_X0); } \
    int16_t  bbox_x1()    const { return i16(OBJ_BBOX_X1); } \
    int16_t  bbox_y0()    const { return i16(OBJ_BBOX_Y0); } \
    int16_t  bbox_y1()    const { return i16(OBJ_BBOX_Y1); } \
    uint16_t type_id()    const { return u16(OBJ_TYPE_ID); } \
    uint16_t partner()    const { return u16(OBJ_PARTNER); } \
    uint16_t sub_slot()   const { return u16(OBJ_SUB_SLOT); } \
    uint16_t sub_end()    const { return u16(OBJ_SUB_END); } \
    uint16_t sub_count()  const { return u16(OBJ_SUB_COUNT); }
#define V2_OBJ_COLUMNS \
    V2_OBJ_COLUMNS_READ \
    void set_partner(uint16_t v)  const { w16(OBJ_PARTNER, v); } \
    void set_alt_pc(uint16_t v)   const { w16(OBJ_ALT_PC, v); }

struct ObjMem {
    uint8_t* s;
    uint16_t slot;
    ObjMem(uint8_t* s_, uint16_t slot_) : s(s_), slot(slot_) {}
    ObjMem(GameState& g, uint16_t slot_) : s(g.ds), slot(slot_) {}   // of a state: its image, with the mirror as below

    uint16_t u16(uint16_t col) const { return ld16u(s + (uint16_t)(slot + col)); }
    void     w16(uint16_t col, uint16_t v) const {
        v2_gs_evac_mirror_w(s, (uint16_t)(slot + col), v);   // stage-4 II.c
        st16(s + (uint16_t)(slot + col), v); }
    // a column's byte: the original's `mov al, [si+col]`, `mov byte ptr [di+col], v`
    uint8_t  u8(uint16_t col) const { return s[(uint16_t)(slot + col)]; }
    void     w8(uint16_t col, uint8_t v) const { v2_objmem_w8(s, (uint16_t)(slot + col), v); }

    V2_OBJ_COLUMNS
};

// The columns of an object of a state that is only read: ObjMem's reads, at the same 16-bit addresses.
struct ObjView {
    const uint8_t* s;
    uint16_t slot;
    ObjView(const GameState& g, uint16_t slot_) : s(g.ds), slot(slot_) {}

    uint16_t u16(uint16_t col) const { return ld16u(s + (uint16_t)(slot + col)); }
    uint8_t  u8(uint16_t col) const { return s[(uint16_t)(slot + col)]; }

    V2_OBJ_COLUMNS_READ
};

// Defined in engine/vm_core.cpp where struct V2VM is visible; declared here so both
// TUs share the vocabulary. Kept as a template-free thin adapter: the
// implementation forwards to vm.ds_read / vm.ds_write (traps preserved).
struct V2VM;
struct ObjRef {
    V2VM& vm;
    uint16_t slot;

    uint16_t u16(uint16_t col) const;                // vm.ds_read(slot + col)
    void     w16(uint16_t col, uint16_t v) const;    // vm.ds_write(slot + col, v)

    V2_OBJ_COLUMNS
};

#undef V2_OBJ_COLUMNS
#undef V2_OBJ_COLUMNS_READ

#endif // V2_OBJ_VIEW_H
