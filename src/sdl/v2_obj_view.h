// v2_obj_view.h — an object's and a sprite slot's columns by name.
//
// The original keeps its objects as parallel columns of words indexed by a slot — `[si + COL]`, si even: the twenty
// object slots (0..26h) and the 128 sprite slots (the objects' own first, the sub-sprites' above them). The state
// has them as records (v2_gamestate.h: V2ObjRec, V2SprRec); a view names the columns of one slot:
//   g.obj_at(si)    of a GameState: ObjMem, which reads and stores; of a `const GameState&` — a render pass's
//                   state, the presenter's snapshot — ObjView, which reads
//   vm.obj_at(si)   of the script VM: ObjRef. Its reads and stores go through vm.ds_read / vm.ds_write, so every
//   vm.self()       diagnostic channel of the VM's operand path keeps firing; self() is the object the VM runs
//   ObjMem{s, si}   of a raw image of the DS (the unit runners)
// A column is read as `o.world_x()` and stored as `o.world_x(v)`. The names are the records' fields — the sprite
// columns carry `spr_` — and are written once, in the state's lists (the FR(...) lines of v2_gamestate.h): a view
// has an accessor for every column the records have. A read gives the column's word as it stands; where the
// original compares it signed the site says so: `(int16_t)o.vel_x()`.
//
// The slot is the original's register, whatever it holds. An even slot inside a table is that record: the view of
// a state reads and stores the record's field (the state's own accessor of the column, element slot >> 1, which
// is the carrier's member). Any other slot — an odd one, one past the table — is what `[si + COL]` reaches there:
// the word at slot + column, the address 16 bits wide, through the state's router. The view of the VM takes every
// column at that address through vm.ds_read / vm.ds_write. The values are the same by either way; the DS is laid
// out as it was.

#ifndef V2_OBJ_VIEW_H
#define V2_OBJ_VIEW_H

#include <cstdint>
#include "engine/words.h"
#include "v2_ds_layout.h"
#include "v2_gamestate.h"   // the state the views are of, and the lists of its records' columns

// The accessors of a view, expanded inside each from the state's record lists: FR(name, column, count, record,
// field) gives `field()` for an object column and `name()` — spr_... — for a sprite column. The reads stand in
// every view, the stores in the views that store.
//   V2_OBJ_COLUMNS*   over the two accesses by address, u16(col) and w16(col, v): the VM's view
//   V2_OBJ_RECORDS*   over the state's own accessors of the column (the view gives its state as sv()): the
//                     element slot >> 1 for an even slot — the record's field while the slot is inside the
//                     table, the word at that address past it — and the word at slot + column for an odd one
#define V2_OBJ_COL_NONE1(name, off)
#define V2_OBJ_COL_NONEN(name, off, n)
#define V2_OBJ_COL_NAME_obj_rec(name, fld) fld
#define V2_OBJ_COL_NAME_spr_rec(name, fld) name
#define V2_OBJ_COL_READ(name, off, n, rec, fld) \
    uint16_t V2_OBJ_COL_NAME_##rec(name, fld)() const { return u16(off); }
#define V2_OBJ_COL_STORE(name, off, n, rec, fld) \
    void     V2_OBJ_COL_NAME_##rec(name, fld)(uint16_t v) const { w16(off, v); }
#define V2_OBJ_REC_READ(name, off, n, rec, fld) \
    uint16_t V2_OBJ_COL_NAME_##rec(name, fld)() const { \
        return (slot & 1) ? sv().name##_at(slot) : sv().name((uint32_t)(slot >> 1)); }
#define V2_OBJ_REC_STORE(name, off, n, rec, fld) \
    void     V2_OBJ_COL_NAME_##rec(name, fld)(uint16_t v) const { \
        V2StateView s(sv()); if (slot & 1) s.name##_at(slot, v); else s.name((uint32_t)(slot >> 1), v); }
#define V2_OBJ_COLUMNS_READ \
    V2_GS_FIELDS_EVAC(V2_OBJ_COL_NONE1, V2_OBJ_COL_NONEN, V2_OBJ_COL_READ)
#define V2_OBJ_COLUMNS \
    V2_OBJ_COLUMNS_READ \
    V2_GS_FIELDS_EVAC(V2_OBJ_COL_NONE1, V2_OBJ_COL_NONEN, V2_OBJ_COL_STORE)
#define V2_OBJ_RECORDS_READ \
    V2_GS_FIELDS_EVAC(V2_OBJ_COL_NONE1, V2_OBJ_COL_NONEN, V2_OBJ_REC_READ)
#define V2_OBJ_RECORDS \
    V2_OBJ_RECORDS_READ \
    V2_GS_FIELDS_EVAC(V2_OBJ_COL_NONE1, V2_OBJ_COL_NONEN, V2_OBJ_REC_STORE)
// The columns the original also takes by the byte: the low byte of the redraw word [slot+114Dh] — the mode — and
// its high byte [slot+114Eh], the count of pending redraws; the low bytes of the two sub-pixel accumulators.
#define V2_OBJ_BYTES_READ \
    uint8_t  spr_dirty_lob() const { return u8(OBJ_DIRTY_MODE); } \
    uint8_t  spr_dirty_hib() const { return u8(OBJ_DIRTY_CNT); } \
    uint8_t  frac_x_lob()    const { return u8(OBJ_FRAC_X); } \
    uint8_t  frac_y_lob()    const { return u8(OBJ_FRAC_Y); }
#define V2_OBJ_BYTES_STORE \
    void     spr_dirty_lob(uint8_t v) const { w8(OBJ_DIRTY_MODE, v); } \
    void     spr_dirty_hib(uint8_t v) const { w8(OBJ_DIRTY_CNT, v); } \
    void     frac_x_lob(uint8_t v)    const { w8(OBJ_FRAC_X, v); } \
    void     frac_y_lob(uint8_t v)    const { w8(OBJ_FRAC_Y, v); }

struct ObjMem {
    V2StateView st;      // the state the object is of (a GameState is one; an image's view)
    uint16_t slot;
    ObjMem(uint8_t* s_, uint16_t slot_) : st(s_), slot(slot_) {}
    ObjMem(GameState& g, uint16_t slot_) : st(g), slot(slot_) {}
    const V2StateView& sv() const { return st; }

    // a column by its address: the word, or the byte — the original's `mov al, [si+col]`, `mov byte ptr [di+col], v`
    uint16_t u16(uint16_t col) const { return st.word((uint16_t)(slot + col)); }
    void     w16(uint16_t col, uint16_t v) const { V2StateView(st).word((uint16_t)(slot + col), v); }
    uint8_t  u8(uint16_t col) const { return st.byte((uint16_t)(slot + col)); }
    void     w8(uint16_t col, uint8_t v) const { V2StateView(st).byte((uint16_t)(slot + col), v); }

    V2_OBJ_RECORDS
    V2_OBJ_BYTES_READ
    V2_OBJ_BYTES_STORE
};

// The columns of an object of a state that is only read: ObjMem's reads, of the same records and addresses.
struct ObjView {
    const GameState& g;
    uint16_t slot;
    ObjView(const GameState& g_, uint16_t slot_) : g(g_), slot(slot_) {}
    const V2StateView& sv() const { return g; }

    uint16_t u16(uint16_t col) const { return g.word((uint16_t)(slot + col)); }
    uint8_t  u8(uint16_t col) const { return g.byte((uint16_t)(slot + col)); }

    V2_OBJ_RECORDS_READ
    V2_OBJ_BYTES_READ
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
    void     w8(uint16_t col, uint8_t v) const;      // vm.ds_write_b(slot + col, v)

    V2_OBJ_COLUMNS
    V2_OBJ_BYTES_STORE
};

// The views of a state's slot (declared in v2_gamestate.h's GameState).
inline ObjMem  GameState::obj_at(uint16_t slot)       { return ObjMem{*this, slot}; }
inline ObjView GameState::obj_at(uint16_t slot) const { return ObjView{*this, slot}; }

#undef V2_OBJ_BYTES_STORE
#undef V2_OBJ_BYTES_READ
#undef V2_OBJ_RECORDS
#undef V2_OBJ_RECORDS_READ
#undef V2_OBJ_COLUMNS
#undef V2_OBJ_COLUMNS_READ
#undef V2_OBJ_REC_STORE
#undef V2_OBJ_REC_READ
#undef V2_OBJ_COL_STORE
#undef V2_OBJ_COL_READ
#undef V2_OBJ_COL_NAME_spr_rec
#undef V2_OBJ_COL_NAME_obj_rec
#undef V2_OBJ_COL_NONEN
#undef V2_OBJ_COL_NONE1

#endif // V2_OBJ_VIEW_H
