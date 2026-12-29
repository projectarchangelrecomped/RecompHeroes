// Adds a card to a Rt2dMaestro menu stream before the game parses it (between Expand2 and
// Rt2dMaestroStreamRead; docs/re/menus/motor.md 4, 5, 6.2, 11.3). The game's reader, keyframes and
// renderer then treat it as one of its own.
//
// The stream is walked in the game's read order (counters drive it; chunk sizes are not trusted).
// Indices are positional, so everything new is appended:
//  - two reps: copies of the source card's and lit card's reps, texture renamed;
//  - two root children: copies of the source objects using those reps, each with a copy of the
//    source's nested anim (it re-places the shape every tick);
//  - root anim: every keyframe item of the card / lit card gets a twin moved by (dx, dy), so the new
//    card enters, leaves and hides with its source; inside the source segment the lit twin stays
//    hidden;
//  - a new segment, copy of the source one: cursor frame and flash moved, the lit card's and the
//    card's items given to the new lit card / card, the source's button objects left out. Its first
//    frame also carries what still differs from the source segment's starting state with the two
//    cards' roles swapped (the game replays deltas from frame 0);
//  - the card that is not selected shows its plain art: in the source segment the new card, in the
//    new segment the source card, are kept visible (sources such as EXTRA's CG Theater hide their
//    plain card under the lit one; OPTIONS keeps it, so EXIT is unchanged by this rule);
//  - cels, FRAME labels, counters and the 0x1B1 / 0x1A5 / 0x1A9 / 0x1B0 chunk sizes.
// tools/re_menus/maestro_exit.py is the reference for the EXIT card (same bytes, maestro_exit_test.cpp).

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "bytes.h"
#include "native_menu.h"

namespace sh::menu {
namespace {

constexpr uint32_t kRwVersion = 0x1400FFFFu;
constexpr size_t kMtxSize = 12 + 12 + 48 + 4;  // 0xD header, 0x1 header, f32[12], u32 type
constexpr size_t kMtxPos = 24 + 9 * 4;         // f32 pos.x, pos.y

void Wr32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v);
    p[1] = uint8_t(v >> 8);
    p[2] = uint8_t(v >> 16);
    p[3] = uint8_t(v >> 24);
}
void Put32(std::vector<uint8_t>& o, uint32_t v) {
    uint8_t b[4];
    Wr32(b, v);
    o.insert(o.end(), b, b + 4);
}
void PutF32(std::vector<uint8_t>& o, float v) { Put32(o, std::bit_cast<uint32_t>(v)); }

// Keyframe item ({mask, object} + payloads by mask), also used as the replayed state of an object
// (mask = the fields set so far).
struct Item {
    uint32_t mask = 0;
    int32_t obj = 0;
    std::array<uint8_t, kMtxSize> mtx{};  // 0x01 matrix chunk, as in the stream
    std::array<uint8_t, 16> cm{};         // 0x02 color offset
    std::array<uint8_t, 16> co{};         // 0x04 color multiplier
    std::array<uint8_t, 8> show{};        // 0x08 {visible, depth}
    std::array<uint8_t, 16> morph{};      // 0x10 morph
    size_t at = 0;                        // where its matrix chunk is in the stream (scanned items)
};

bool SameField(const Item& a, const Item& b, uint32_t bit) {
    switch (bit) {
    case 1: return a.mtx == b.mtx;
    case 2: return a.cm == b.cm;
    case 4: return a.co == b.co;
    case 8: return a.show == b.show;
    default: return a.morph == b.morph;
    }
}
void CopyField(Item& d, const Item& s, uint32_t bit) {
    switch (bit) {
    case 1: d.mtx = s.mtx; break;
    case 2: d.cm = s.cm; break;
    case 4: d.co = s.co; break;
    case 8: d.show = s.show; break;
    default: d.morph = s.morph; break;
    }
}
constexpr uint32_t kBits[5] = {1, 2, 4, 8, 0x10};

void Serialize(const Item& it, std::vector<uint8_t>& o) {
    Put32(o, it.mask);
    Put32(o, uint32_t(it.obj));
    if (it.mask & 1) o.insert(o.end(), it.mtx.begin(), it.mtx.end());
    if (it.mask & 2) o.insert(o.end(), it.cm.begin(), it.cm.end());
    if (it.mask & 4) o.insert(o.end(), it.co.begin(), it.co.end());
    if (it.mask & 8) o.insert(o.end(), it.show.begin(), it.show.end());
    if (it.mask & 0x10) o.insert(o.end(), it.morph.begin(), it.morph.end());
}

void Move(std::array<uint8_t, kMtxSize>& m, float dx, float dy) {
    float x = std::bit_cast<float>(Le32(&m[kMtxPos]));
    float y = std::bit_cast<float>(Le32(&m[kMtxPos + 4]));
    x = x + dx;
    y = y + dy;
    Wr32(&m[kMtxPos], std::bit_cast<uint32_t>(x));
    Wr32(&m[kMtxPos + 4], std::bit_cast<uint32_t>(y));
}

Item Twin(const Item& it, int32_t obj, bool move, float dx, float dy) {
    Item t = it;
    t.obj = obj;
    if (move && (t.mask & 1)) Move(t.mtx, dx, dy);
    return t;
}

// The same item with its object made visible (if it sets visibility): the unselected card.
Item Shown(Item it) {
    if (it.mask & 8) Wr32(&it.show[0], 1);
    return it;
}

Item ShowItem(int32_t obj, uint32_t visible, int32_t depth) {
    Item t;
    t.mask = 8;
    t.obj = obj;
    Wr32(&t.show[0], visible);
    Wr32(&t.show[4], uint32_t(depth));
    return t;
}

void Merge(Item& into, const Item& changes) {
    for (uint32_t bit : kBits)
        if (changes.mask & bit) CopyField(into, changes, bit);
    into.mask |= changes.mask;
}

// What takes an object from `have` to `want`.
Item Difference(int32_t obj, const Item& want, const Item& have) {
    Item d;
    d.obj = obj;
    for (uint32_t bit : kBits)
        if ((want.mask & bit) && (!(have.mask & bit) || !SameField(want, have, bit))) {
            d.mask |= bit;
            CopyField(d, want, bit);
        }
    return d;
}

using State = std::map<int32_t, Item>;
void Apply(State& st, const std::vector<Item>& items) {
    for (const Item& it : items) {
        Item& o = st[it.obj];
        o.obj = it.obj;
        Merge(o, it);
    }
}

// ---- scan: the game's read order, keeping the offsets the rewrite needs ----
struct Label {
    std::string name;
    uint32_t type;
    int32_t value;
};
struct Picture {
    size_t start, end;
    std::string texture;
};
struct Rep {
    size_t start, end;
    std::vector<Picture> pictures;                   // in drawing order: the last one covers the others
    std::vector<std::pair<size_t, uint32_t>> names;  // texture name string payload: offset, size
};
struct Child {
    size_t start, end;
    std::vector<size_t> shapes;  // offsets of the shapes' rep index
};
struct Frame {
    size_t size_at, nitems_at, end;
    uint32_t size;
    uint8_t time[4], hdr[8];
    std::vector<Item> items;
};
struct Cel {
    int32_t label, frame;
    std::vector<int32_t> buttons;
};
struct Anim {
    size_t ncels_at, cels_end, pos_at, size_at, nframes_at, end;
    int32_t parent, pos;
    std::vector<Cel> cels;
    std::vector<Frame> frames;
};
struct Scan {
    size_t nlabels_at, labels_end, scene_size_at, nchildren_at, nreps_at, reps_end, children_end, nanims_at, end;
    std::vector<Label> labels;
    std::vector<Rep> reps;
    std::vector<Child> children;
    std::vector<int32_t> button_objs;
    std::vector<Anim> anims;
};

struct Reader {
    const uint8_t* b;
    size_t n, p = 0;
    bool bad = false;
    std::string why;

    Reader(const uint8_t* buf, size_t size) : b(buf), n(size) {}

    bool Need(size_t k) {
        if (!bad && k > n - p) Fail("truncated stream");
        return !bad;
    }
    void Fail(const char* w) {
        if (!bad) why = w;
        bad = true;
    }
    uint32_t U() {
        if (!Need(4)) return 0;
        uint32_t v = Le32(b + p);
        p += 4;
        return v;
    }
    int32_t I() { return int32_t(U()); }
    void Skip(size_t k) {
        if (Need(k)) p += k;
    }
    void SkipN(int32_t count, size_t each) {
        if (count > 0 && Need(size_t(count) * each)) p += size_t(count) * each;
    }
    uint32_t Chunk(uint32_t id) {
        uint32_t t = U(), sz = U(), v = U();
        if (!bad && (t != id || v != kRwVersion)) Fail("unexpected chunk");
        return sz;
    }
    void Matrix() {
        Chunk(0xD);
        Chunk(1);
        Skip(48 + 4);
    }
    void Path(int depth = 0) {
        Chunk(0x1A1);
        if (U() != 1 && !bad) Fail("path version");
        uint32_t nodes = U(), flags = U();
        U();
        if (!bad && nodes > (n - p) / 24) Fail("path size");
        Skip(size_t(nodes) * 24);
        if (!bad && (flags & 4)) {
            if (depth > 64) return Fail("path depth");
            Path(depth + 1);
        }
    }
    // Returns true with the texture name payload if the brush is textured.
    bool Brush(size_t& name_at, uint32_t& name_size) {
        Chunk(0x1A2);
        if (U() != 1 && !bad) Fail("brush version");
        Skip(24 * 4 + 8);
        if (!U() || bad) return false;
        uint32_t sz = Chunk(6);
        if (bad || sz > n - p) {
            Fail("texture size");
            return false;
        }
        size_t end = p + sz;
        Chunk(1);
        Skip(4);
        name_size = Chunk(2);
        name_at = p;
        if (bad || name_size > n - p) {
            Fail("texture name");
            return false;
        }
        p = end;
        return true;
    }
    void Object(std::vector<size_t>& shapes, int depth) {
        if (depth > 64) return Fail("scene depth");
        U();
        uint32_t type = U();
        U();
        Skip(32);
        Matrix();
        if (bad) return;
        switch (type) {
        case 1: {
            uint32_t count = U();
            for (uint32_t k = 0; k < count && !bad; k++) Object(shapes, depth + 1);
            break;
        }
        case 2:
            shapes.push_back(p);
            U();
            break;
        case 3: Path(); break;
        case 4: {
            uint32_t len = U();
            U();
            Skip(size_t(len) + 1);
            len = U();
            Skip(size_t(len) + 1);
            size_t at = 0;
            uint32_t sz = 0;
            Brush(at, sz);
            break;
        }
        default: Fail("object type");
        }
    }
    Item KeyItem() {
        Item it;
        it.mask = U();
        it.obj = I();
        if (it.mask & ~0x1Fu) Fail("keyframe mask");
        auto take = [&](uint8_t* dst, size_t k) {
            if (Need(k)) {
                std::memcpy(dst, b + p, k);
                p += k;
            }
        };
        if (it.mask & 1) {
            size_t st = p;
            Matrix();
            if (!bad) std::memcpy(it.mtx.data(), b + st, kMtxSize);
            it.at = st;
        }
        if (it.mask & 2) take(it.cm.data(), 16);
        if (it.mask & 4) take(it.co.data(), 16);
        if (it.mask & 8) take(it.show.data(), 8);
        if (it.mask & 0x10) take(it.morph.data(), 16);
        return it;
    }
};

bool ScanStream(const uint8_t* buf, size_t size, Scan& s, std::string& why) {
    Reader r(buf, size);
    r.Chunk(0x1B1);
    r.Skip(4 + 16);
    s.nlabels_at = r.p;
    uint32_t nl = r.U();
    for (uint32_t k = 0; k < nl && !r.bad; k++) {
        uint32_t len = r.U();
        if (!r.Need(len)) break;
        const char* c = reinterpret_cast<const char*>(buf + r.p);
        const void* nul = std::memchr(c, 0, len);
        Label l;
        l.name.assign(c, nul ? size_t(static_cast<const char*>(nul) - c) : size_t(len));
        r.p += len;
        l.type = r.U();
        l.value = r.I();
        s.labels.push_back(std::move(l));
    }
    s.labels_end = r.p;
    if (r.I() <= 0 && !r.bad) r.Fail("no scene");
    s.scene_size_at = r.p + 4;
    r.Chunk(0x1A5);
    r.U();
    uint32_t root_type = r.U();
    r.U();
    r.Skip(32);
    r.Matrix();
    if (root_type != 1 && !r.bad) r.Fail("root is not a scene");
    s.nchildren_at = r.p;
    uint32_t nch = r.U();
    s.nreps_at = r.p;
    uint32_t nrep = r.U();
    for (uint32_t k = 0; k < nrep && !r.bad; k++) {
        Rep rep;
        rep.start = r.p;
        r.U();
        uint32_t nodes = r.U();
        for (uint32_t q = 0; q < nodes && !r.bad; q++) {
            const size_t start = r.p;
            if (!(r.U() & 4)) continue;
            r.I();
            r.Path();
            size_t at = 0;
            uint32_t sz = 0;
            if (!r.Brush(at, sz)) continue;
            rep.names.emplace_back(at, sz);
            const char* name = reinterpret_cast<const char*>(buf + at);
            rep.pictures.push_back({start, r.p, std::string(name, std::find(name, name + sz, '\0'))});
        }
        rep.end = r.p;
        s.reps.push_back(std::move(rep));
    }
    s.reps_end = r.p;
    for (uint32_t k = 0; k < nch && !r.bad; k++) {
        Child c;
        c.start = r.p;
        r.Object(c.shapes, 0);
        c.end = r.p;
        s.children.push_back(std::move(c));
    }
    s.children_end = r.p;
    int32_t nb = r.I();
    r.I();
    int32_t nt = r.I();
    for (int32_t k = 0; k < nb && !r.bad; k++) {
        r.I();
        s.button_objs.push_back(r.I());
        r.U();
        r.SkipN(nt, 4);
    }
    r.SkipN(r.I(), 4);   // message lists
    r.SkipN(r.I(), 16);  // messages
    s.nanims_at = r.p;
    int32_t na = r.I();
    for (int32_t a = 0; a < na && !r.bad; a++) {
        Anim an;
        an.ncels_at = r.p;
        int32_t nc = r.I();
        for (int32_t c = 0; c < nc && !r.bad; c++) {
            Cel cel;
            cel.label = r.I();
            cel.frame = r.I();
            int32_t nbt = r.I();
            for (int32_t q = 0; q < nbt && !r.bad; q++) cel.buttons.push_back(r.I());
            r.I();
            an.cels.push_back(std::move(cel));
        }
        an.cels_end = r.p;
        an.parent = r.I();
        an.pos_at = r.p;
        an.pos = r.I();
        an.size_at = r.p + 4;
        if (r.U() != 0x1A9 && !r.bad) r.Fail("anim chunk");
        r.U();
        r.U();
        an.nframes_at = r.p;
        uint32_t nf = r.U();
        for (uint32_t f = 0; f < nf && !r.bad; f++) {
            Frame fr;
            if (!r.Need(4)) break;
            std::memcpy(fr.time, buf + r.p, 4);
            r.p += 4;
            fr.size_at = r.p + 4;
            fr.size = r.Chunk(0x1B0);
            if (!r.Need(8)) break;
            std::memcpy(fr.hdr, buf + r.p, 8);
            r.p += 8;
            fr.nitems_at = r.p;
            uint32_t ni = r.U();
            for (uint32_t q = 0; q < ni && !r.bad; q++) fr.items.push_back(r.KeyItem());
            fr.end = r.p;
            an.frames.push_back(std::move(fr));
        }
        an.end = r.p;
        s.anims.push_back(std::move(an));
    }
    s.end = r.p;
    if (r.bad) why = r.why;
    return !r.bad;
}

uint32_t CountMatrices(const std::vector<Item>& items) {
    uint32_t n = 0;
    for (const Item& it : items) n += (it.mask & 1) ? 1 : 0;
    return n;
}

size_t Fail(std::string* err, const std::string& why) {
    if (err) *err = why;
    return 0;
}

float PosX(const Item& it) { return std::bit_cast<float>(Le32(&it.mtx[kMtxPos])); }
bool Visible(const Item& it) { return (it.mask & 8) && Le32(&it.show[0]) != 0; }

// The path of a rep's first node (a rectangle) resized to w x h, from its left and top edges or about
// its centre; the distances along the path follow.
bool ResizeRep(std::vector<uint8_t>& rb, float w, float h, bool top_left) {
    size_t p = 8;  // {ver, nodes}
    if (rb.size() < p + 8 + 12 + 16 || !(Le32(&rb[p]) & 4)) return false;
    p += 8;  // {has, node flag}
    if (Le32(&rb[p]) != 0x1A1u) return false;
    p += 12;
    const uint32_t n = Le32(&rb[p + 4]);
    p += 16;  // {1, nodes, flags, inset}
    if (n < 2 || p + size_t(n) * 24 > rb.size()) return false;
    auto at = [&](uint32_t i, int f) { return &rb[p + size_t(i) * 24 + 4 + size_t(f) * 4]; };
    auto get = [&](uint32_t i, int f) { return std::bit_cast<float>(Le32(at(i, f))); };
    float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
    for (uint32_t i = 0; i < n; i++) {
        x0 = std::min(x0, get(i, 0)), x1 = std::max(x1, get(i, 0));
        y0 = std::min(y0, get(i, 1)), y1 = std::max(y1, get(i, 1));
    }
    const float nx0 = top_left ? x0 : 0.5f * (x0 + x1 - w), ny1 = top_left ? y1 : 0.5f * (y0 + y1 + h);
    float px = 0.f, py = 0.f, dist = 0.f;
    for (uint32_t i = 0; i < n; i++) {
        const float x = get(i, 0) - x0 < x1 - get(i, 0) ? nx0 : nx0 + w;
        const float y = get(i, 1) - y0 < y1 - get(i, 1) ? ny1 - h : ny1;
        if (i) dist += std::hypot(x - px, y - py);
        Wr32(at(i, 0), std::bit_cast<uint32_t>(x));
        Wr32(at(i, 1), std::bit_cast<uint32_t>(y));
        Wr32(at(i, 4), std::bit_cast<uint32_t>(dist));
        px = x, py = y;
    }
    return true;
}

// ---- what AddCard and AddEntry share ----

// The stream, and the segment of its root animation that the new one is a copy of.
struct Source {
    Scan scan;
    int32_t root_index = -1;
    int32_t first = 0, length = 0;  // its frames
    std::vector<int32_t> labels;    // those that mark it, in scan.labels

    Anim& root() { return scan.anims[size_t(root_index)]; }
};

// Null, or why it cannot be done.
const char* Open(const uint8_t* buf, size_t size, std::span<const char* const> labels, const char* new_label, Source& src,
                 std::string& why) {
    Scan& s = src.scan;
    if (!ScanStream(buf, size, s, why)) return why.c_str();
    const auto find_label = [&](std::string_view name) {
        for (size_t i = 0; i < s.labels.size(); i++)
            if (s.labels[i].type == 2 && s.labels[i].name == name) return int32_t(i);
        return -1;
    };
    if (find_label(new_label) >= 0) return "already patched";
    for (const char* name : labels) {
        src.labels.push_back(find_label(name));
        if (src.labels.back() < 0) return "source labels missing";
    }
    for (size_t a = 0; a < s.anims.size() && src.root_index < 0; a++)
        if (s.anims[a].parent == -1) src.root_index = int32_t(a);
    if (src.root_index < 0) return "no root anim";
    const Anim& root = src.root();
    const int32_t last = s.labels[size_t(src.labels.back())].value;
    src.first = s.labels[size_t(src.labels.front())].value;
    src.length = last - src.first + 1;
    if (src.first <= 0 || src.length < 2 || last >= int32_t(root.frames.size()) || root.cels.size() != root.frames.size())
        return "source segment out of range";
    return nullptr;
}

// The new root children, and the pictures (reps) of those that have their own.
struct Copies {
    std::vector<uint8_t> children, reps;
    std::vector<int32_t> of;  // the child each one is a copy of
    uint32_t num_reps = 0;
};

// Copies a root child. With `tex` it gets its own copy of its picture, with that texture and, if w is not 0, that size.
// Null, or why it cannot be done.
const char* CopyChild(const uint8_t* buf, const Scan& s, int32_t child, const char* tex, float w, float h, bool top_left,
                      Copies& copies) {
    const Child& c = s.children[size_t(child)];
    std::vector<uint8_t> cb(buf + c.start, buf + c.end);
    if (tex) {
        std::set<uint32_t> used;
        for (size_t at : c.shapes) used.insert(Le32(buf + at));
        if (used.size() != 1) return "object without a single rep";
        const uint32_t rep = *used.begin();
        if (rep >= s.reps.size() || s.reps[rep].names.empty()) return "rep without texture";
        const Rep& r = s.reps[rep];
        std::vector<uint8_t> rb(buf + r.start, buf + r.end);
        const size_t tl = std::strlen(tex) + 1;
        for (const auto& [at, n] : r.names) {
            if (tl > n) return "texture name too long";
            uint8_t* d = rb.data() + (at - r.start);
            std::memset(d, 0, n);
            std::memcpy(d, tex, tl);
        }
        if (w > 0.f && h > 0.f && !ResizeRep(rb, w, h, top_left)) return "rep path";
        copies.reps.insert(copies.reps.end(), rb.begin(), rb.end());
        for (size_t at : c.shapes) Wr32(cb.data() + (at - c.start), uint32_t(s.reps.size()) + copies.num_reps);
        copies.num_reps++;
    }
    copies.children.insert(copies.children.end(), cb.begin(), cb.end());
    copies.of.push_back(child);
    return nullptr;
}

using Frames = std::vector<std::vector<Item>>;  // the items of each frame

// Writes the stream with everything new at the end of its list. `bytes` is the stream, `added` goes in the frames there
// were and `segment` is the new ones: the source's once or more times.
// The exporter's 0x1B0 / 0x1A9 sizes are the payload minus 12 per matrix item, plus 12; the reader ignores them, the
// deltas keep that relation.
size_t Append(uint8_t* buf, size_t cap, std::vector<uint8_t> bytes, Source& src, const Copies& copies, const Frames& added,
              const Frames& segment, std::span<const char* const> labels, std::string* err) {
    const Scan& s = src.scan;
    const Anim& A = src.root();
    const int32_t nfr = int32_t(A.frames.size()), nseg = int32_t(segment.size());
    std::vector<uint8_t> new_labels;
    for (size_t k = 0; k < labels.size(); k++) {
        size_t n = std::strlen(labels[k]) + 1;
        Put32(new_labels, uint32_t(n));
        new_labels.insert(new_labels.end(), labels[k], labels[k] + n);
        Put32(new_labels, 2);
        Put32(new_labels, uint32_t(nfr + s.labels[size_t(src.labels[k])].value - src.first + (k > 0 ? nseg - src.length : 0)));
    }
    std::vector<uint8_t> new_cels;
    for (int32_t j = 0; j < nseg; j++) {
        int32_t lab = -1;
        for (size_t k = 0; k < labels.size(); k++)
            if (A.cels[size_t(src.first + j % src.length)].label == src.labels[k] &&
                (k == 0 ? j < src.length : j >= nseg - src.length))
                lab = int32_t(s.labels.size() + k);
        Put32(new_cels, uint32_t(lab));
        Put32(new_cels, uint32_t(nfr + j));
        Put32(new_cels, 0);
        Put32(new_cels, uint32_t(-1));
    }
    struct Insert {
        size_t at;
        int order;
        std::vector<uint8_t> bytes;
    };
    std::vector<Insert> ins;
    std::vector<std::pair<size_t, uint32_t>> pat;
    int64_t frames_delta = 0, size_delta = 0;
    for (size_t k = 0; k < A.frames.size(); k++) {
        if (added[k].empty()) continue;
        const Frame& fr = A.frames[k];
        std::vector<uint8_t> x;
        for (const Item& it : added[k]) Serialize(it, x);
        int64_t dsz = int64_t(x.size()) - 12 * int64_t(CountMatrices(added[k]));
        frames_delta += int64_t(x.size());
        size_delta += dsz;
        pat.emplace_back(fr.size_at, uint32_t(int64_t(fr.size) + dsz));
        pat.emplace_back(fr.nitems_at, uint32_t(fr.items.size() + added[k].size()));
        ins.push_back({fr.end, 0, std::move(x)});
    }
    std::vector<uint8_t> new_frames;
    for (int32_t j = 0; j < nseg; j++) {
        const Frame& from = A.frames[size_t(src.first + j % src.length)];
        const std::vector<Item>& items = segment[size_t(j)];
        std::vector<uint8_t> x, xs;
        for (const Item& it : items) Serialize(it, x);
        for (const Item& it : from.items) Serialize(it, xs);
        int64_t dsz = int64_t(x.size()) - int64_t(xs.size()) -
                      12 * (int64_t(CountMatrices(items)) - int64_t(CountMatrices(from.items)));
        size_t start = new_frames.size();
        PutF32(new_frames, float(double(nfr + j) / 60.0));
        Put32(new_frames, 0x1B0);
        Put32(new_frames, uint32_t(int64_t(from.size) + dsz));
        Put32(new_frames, kRwVersion);
        new_frames.insert(new_frames.end(), from.hdr, from.hdr + 8);
        Put32(new_frames, uint32_t(items.size()));
        new_frames.insert(new_frames.end(), x.begin(), x.end());
        size_delta += int64_t(new_frames.size() - start) - 12 * int64_t(CountMatrices(items));
    }
    frames_delta += int64_t(new_frames.size());
    // nested anims of the copies
    std::vector<uint8_t> new_anims;
    uint32_t n_new_anims = 0;
    for (size_t i = 0; i < copies.of.size(); i++)
        for (const Anim& x : s.anims)
            if (x.parent == src.root_index && x.pos == copies.of[i]) {
                size_t at = new_anims.size();
                new_anims.insert(new_anims.end(), buf + x.ncels_at, buf + x.end);
                Wr32(new_anims.data() + at + (x.pos_at - x.ncels_at), uint32_t(s.children.size() + i));
                n_new_anims++;
            }
    pat.emplace_back(s.nlabels_at, uint32_t(s.labels.size() + labels.size()));
    pat.emplace_back(s.scene_size_at, Le32(buf + s.scene_size_at) + uint32_t(copies.reps.size() + copies.children.size()));
    pat.emplace_back(s.nchildren_at, uint32_t(s.children.size() + copies.of.size()));
    pat.emplace_back(s.nreps_at, uint32_t(s.reps.size()) + copies.num_reps);
    pat.emplace_back(A.ncels_at, uint32_t(nfr + nseg));
    pat.emplace_back(A.size_at, uint32_t(int64_t(Le32(buf + A.size_at)) + size_delta));
    pat.emplace_back(A.nframes_at, uint32_t(nfr + nseg));
    pat.emplace_back(s.nanims_at, uint32_t(s.anims.size() + n_new_anims));
    ins.push_back({s.labels_end, 0, std::move(new_labels)});
    ins.push_back({s.reps_end, 0, copies.reps});
    ins.push_back({s.children_end, 0, copies.children});
    ins.push_back({A.cels_end, 0, std::move(new_cels)});
    ins.push_back({A.end, 1, std::move(new_frames)});
    ins.push_back({s.end, 2, std::move(new_anims)});
    int64_t total = 0;
    for (const Insert& i : ins) total += int64_t(i.bytes.size());
    pat.emplace_back(4, uint32_t(int64_t(Le32(buf + 4)) + total - (frames_delta - size_delta)));

    const size_t out_size = bytes.size() + size_t(total);
    if (out_size > cap) return Fail(err, "buffer too small");
    for (const auto& [at, v] : pat) Wr32(bytes.data() + at, v);
    std::stable_sort(ins.begin(), ins.end(), [](const Insert& a, const Insert& b) {
        return a.at != b.at ? a.at < b.at : a.order < b.order;
    });
    std::vector<uint8_t> out;
    out.reserve(out_size);
    size_t cur = 0;
    for (const Insert& i : ins) {
        out.insert(out.end(), bytes.begin() + ptrdiff_t(cur), bytes.begin() + ptrdiff_t(i.at));
        out.insert(out.end(), i.bytes.begin(), i.bytes.end());
        cur = i.at;
    }
    out.insert(out.end(), bytes.begin() + ptrdiff_t(cur), bytes.end());
    std::memcpy(buf, out.data(), out.size());
    if (err) err->clear();
    return out.size();
}

}  // namespace

size_t AddCard(uint8_t* buf, size_t size, size_t cap, const CardSpec& spec, std::string* err) {
    if (!buf || !spec.plain_tex || !spec.lit_tex) return Fail(err, "bad arguments");
    Source src;
    std::string why;
    if (const char* e = Open(buf, size, spec.src_labels, spec.new_labels[0], src, why)) return Fail(err, e);
    const Scan& s = src.scan;
    const Anim& A = src.root();
    const int32_t card = spec.card, lit = spec.lit;
    const int32_t f0 = src.first, len = src.length, f1 = f0 + len - 1;
    const int32_t nfr = int32_t(A.frames.size()), nch = int32_t(s.children.size());
    if (std::max({card, lit, spec.moved[0], spec.moved[1]}) >= nch) return Fail(err, "few children");
    const float dx = spec.dx, dy = spec.dy;
    const int32_t new_card = nch, new_lit = nch + 1;
    auto moved = [&](int32_t o) { return o == spec.moved[0] || o == spec.moved[1]; };

    Copies copies;
    for (const auto& [object, tex] : {std::pair{card, spec.plain_tex}, std::pair{lit, spec.lit_tex}})
        if (const char* e = CopyChild(buf, s, object, tex, 0.f, 0.f, false, copies)) return Fail(err, e);

    // the source's button objects (buttons of its cels): left out of the new segment
    std::set<int32_t> drop;
    for (int32_t k = f0; k <= f1; k++)
        for (int32_t bi : A.cels[size_t(k)].buttons)
            if (bi >= 0 && size_t(bi) < s.button_objs.size()) drop.insert(s.button_objs[size_t(bi)]);
    drop.erase(card);
    drop.erase(lit);
    drop.erase(spec.moved[0]);
    drop.erase(spec.moved[1]);

    State st;
    for (int32_t k = 0; k <= f0; k++) Apply(st, A.frames[size_t(k)].items);
    auto lit_it = st.find(lit);
    if (lit_it == st.end() || !(lit_it->second.mask & 8)) return Fail(err, "lit card has no depth");
    const int32_t lit_depth = int32_t(Le32(&lit_it->second.show[4]));

    // twins in the existing frames
    Frames added(static_cast<size_t>(nfr));
    for (int32_t k = 0; k < nfr; k++) {
        const auto& items = A.frames[size_t(k)].items;
        auto& ex = added[size_t(k)];
        const bool in_src = k >= f0 && k <= f1;
        for (const Item& it : items)
            if (it.obj == card) {
                const Item t = Twin(it, new_card, true, dx, dy);
                ex.push_back(in_src ? Shown(t) : t);
            }
        if (in_src) {
            if (k == f0) ex.push_back(ShowItem(new_lit, 0, lit_depth));
        } else {
            for (const Item& it : items)
                if (it.obj == lit) ex.push_back(Twin(it, new_lit, true, dx, dy));
        }
    }

    // the new segment
    Frames seg(static_cast<size_t>(len));
    for (int32_t j = 0; j < len; j++) {
        const auto& items = A.frames[size_t(f0 + j)].items;
        auto& out = seg[size_t(j)];
        for (const Item& it : items) {
            if (drop.count(it.obj)) continue;
            if (it.obj == lit)
                out.push_back(Twin(it, new_lit, true, dx, dy));
            else if (it.obj == card)
                out.push_back(Shown(it));
            else
                out.push_back(Twin(it, it.obj, moved(it.obj), dx, dy));
        }
        for (const Item& it : items)
            if (it.obj == card) out.push_back(Twin(it, new_card, true, dx, dy));
    }
    // its first frame: whatever still differs from the state the source segment starts with
    State pst, cst;
    for (int32_t k = 0; k < nfr; k++) {
        Apply(cst, A.frames[size_t(k)].items);
        Apply(cst, added[size_t(k)]);
        if (k == f0) pst = cst;
    }
    Apply(cst, seg[0]);
    std::set<int32_t> keys;
    for (const auto& kv : pst) keys.insert(kv.first);
    for (const auto& kv : cst) keys.insert(kv.first);
    std::vector<Item> fix;
    for (int32_t o : keys) {
        auto pi = pst.find(o);
        Item want = pi != pst.end() ? pi->second : Item{};
        if (o == new_lit) {
            want = pst[lit];
            if (want.mask & 1) Move(want.mtx, dx, dy);
        } else if (o == new_card) {
            want = pst[card];
            want.obj = new_card;
            if (want.mask & 1) Move(want.mtx, dx, dy);
        } else if (o == card) {
            want = Shown(pst[card]);
        } else if (o == lit) {
            want.mask |= 8;
            Wr32(&want.show[0], 0);
            Wr32(&want.show[4], uint32_t(lit_depth));
        } else if (moved(o)) {
            if (want.mask & 1) Move(want.mtx, dx, dy);
        } else if (drop.count(o)) {
            auto ci = cst.find(o);
            want = Item{};
            if (ci != cst.end() && (ci->second.mask & 8) && Le32(&ci->second.show[0]) != 0)
                want = ShowItem(o, 0, int32_t(Le32(&ci->second.show[4])));
        }
        const Item f = Difference(o, want, cst.count(o) ? cst[o] : Item{});
        if (f.mask) fix.push_back(f);
    }
    seg[0].insert(seg[0].end(), fix.begin(), fix.end());
    return Append(buf, cap, {buf, buf + size}, src, copies, added, seg, spec.new_labels, err);
}

size_t AddEntry(uint8_t* buf, size_t size, size_t cap, const EntrySpec& spec, std::string* err) {
    if (!buf || spec.objs.empty()) return Fail(err, "bad arguments");
    Source src;
    std::string why;
    if (const char* e = Open(buf, size, spec.tpl_labels, spec.new_labels[0], src, why)) return Fail(err, e);
    const Scan& s = src.scan;
    Anim& A = src.root();
    const int32_t f0 = src.first, len = src.length;
    const int32_t nfr = int32_t(A.frames.size()), nch = int32_t(s.children.size());
    const int32_t nobj = int32_t(spec.objs.size());
    auto bad_obj = [&](int32_t o) { return o < 0 || o >= nch; };
    if (bad_obj(spec.cursor)) return Fail(err, "few children");
    for (int32_t o : spec.shift)
        if (bad_obj(o)) return Fail(err, "few children");
    for (const EntryObject& o : spec.objs) {
        if (bad_obj(o.clone) || (o.give != -1 && bad_obj(o.give))) return Fail(err, "few children");
        for (const FollowRange& r : o.follow)
            if ((r.src != -1 && bad_obj(r.src)) || r.k0 < 0 || r.k1 >= nfr || r.k0 > r.k1)
                return Fail(err, "bad follow range");
    }

    std::vector<uint8_t> pb(buf, buf + size);
    // room for the entry: every root keyframe of those objects moved
    const std::set<int32_t> shift(spec.shift.begin(), spec.shift.end());
    if (spec.shift_dx != 0.f)
        for (Frame& fr : A.frames)
            for (Item& it : fr.items)
                if ((it.mask & 1) && shift.count(it.obj)) {
                    Move(it.mtx, spec.shift_dx, 0.f);
                    std::memcpy(pb.data() + it.at, it.mtx.data(), kMtxSize);
                }

    Copies copies;
    for (const EntryObject& o : spec.objs)
        if (const char* e = CopyChild(buf, s, o.clone, o.tex, o.w, o.h, o.top_left, copies)) return Fail(err, e);

    // the sources' state in every existing frame
    std::set<int32_t> srcs;
    for (const EntryObject& o : spec.objs)
        for (const FollowRange& r : o.follow)
            if (r.src >= 0) srcs.insert(r.src);
    std::vector<State> snap(static_cast<size_t>(nfr));
    {
        State st;
        for (int32_t k = 0; k < nfr; k++) {
            Apply(st, A.frames[size_t(k)].items);
            for (int32_t o : srcs)
                if (auto it = st.find(o); it != st.end()) snap[size_t(k)][o] = it->second;
        }
    }
    // the new objects in the existing frames: deltas of the state each one takes, frame by frame
    Frames added(static_cast<size_t>(nfr));
    for (int32_t i = 0; i < nobj; i++) {
        const EntryObject& o = spec.objs[size_t(i)];
        const int32_t id = nch + i;
        std::vector<std::pair<float, float>> xr(o.follow.size(), {1e30f, -1e30f});
        for (size_t q = 0; q < o.follow.size(); q++) {
            const FollowRange& r = o.follow[q];
            if (r.src < 0) continue;
            for (int32_t k = r.k0; k <= r.k1; k++)
                if (auto f = snap[size_t(k)].find(r.src); f != snap[size_t(k)].end() && (f->second.mask & 1) &&
                                                          Visible(f->second))
                    xr[q].first = std::min(xr[q].first, PosX(f->second)),
                    xr[q].second = std::max(xr[q].second, PosX(f->second));
        }
        Item cur = ShowItem(id, 0, -666), prev;
        for (int32_t k = 0; k < nfr; k++) {
            size_t q = 0;
            while (q < o.follow.size() && !(o.follow[q].k0 <= k && k <= o.follow[q].k1)) q++;
            if (q < o.follow.size() && o.follow[q].src >= 0) {
                const FollowRange& r = o.follow[q];
                if (auto f = snap[size_t(k)].find(r.src); f != snap[size_t(k)].end()) {
                    Item d = f->second;
                    d.obj = id;
                    d.mask &= 0x0Fu;
                    if (d.mask & 1) {
                        float p = 1.f;
                        if (r.converge && xr[q].second - xr[q].first > 1e-3f)
                            p = std::clamp((PosX(d) - xr[q].first) / (xr[q].second - xr[q].first), 0.f, 1.f);
                        Move(d.mtx, r.dx * p, r.dy * p);
                    }
                    if (d.mask & 8) Wr32(&d.show[4], uint32_t(o.depth));
                    Merge(cur, d);
                }
            }
            const Item out = Difference(id, cur, prev);
            if (out.mask) {
                added[size_t(k)].push_back(out);
                Merge(prev, out);
            }
        }
    }

    // the new segment: the template's, with the given objects' items on the new ones
    const int32_t nseg = len * std::max<int32_t>(1, spec.loops);
    Frames seg(static_cast<size_t>(nseg));
    for (int32_t j = 0; j < nseg; j++)
        for (const Item& it : A.frames[size_t(f0 + j % len)].items) {
            int32_t gi = -1;
            for (int32_t i = 0; i < nobj && gi < 0; i++)
                if (spec.objs[size_t(i)].give == it.obj) gi = i;
            if (gi >= 0) {
                const EntryObject& o = spec.objs[size_t(gi)];
                Item t = Twin(it, nch + gi, true, o.gdx, o.gdy);
                if (t.mask & 8) Wr32(&t.show[4], uint32_t(o.depth));
                seg[size_t(j)].push_back(t);
            } else if (it.obj == spec.cursor) {
                Item t = Twin(it, it.obj, true, spec.cdx, spec.cdy);
                if (t.mask & 8) Wr32(&t.show[4], uint32_t(spec.cursor_depth));
                seg[size_t(j)].push_back(t);
            } else {
                seg[size_t(j)].push_back(it);
            }
        }
    // spinning objects: upright, scale 1, one turn over the segment (a matrix item on every frame, at the
    // position its first given item had)
    for (int32_t i = 0; i < nobj; i++) {
        if (!spec.objs[size_t(i)].spin) continue;
        const int32_t id = nch + i;
        const Item* base = nullptr;
        for (const auto& fr : seg) {
            for (const Item& it : fr)
                if (it.obj == id && (it.mask & 1)) { base = &it; break; }
            if (base) break;
        }
        if (!base) return Fail(err, "spinning object without a matrix");
        const std::array<uint8_t, kMtxSize> proto = base->mtx;
        for (int32_t j = 0; j < nseg; j++) {
            const float a = 6.2831853f * float(j) / float(nseg), c = std::cos(a), sn = std::sin(a);
            std::array<uint8_t, kMtxSize> m = proto;
            const float v[9] = {c, sn, 0.f, -sn, c, 0.f, 0.f, 0.f, 1.f};
            for (int q = 0; q < 9; q++) Wr32(&m[24 + size_t(q) * 4], std::bit_cast<uint32_t>(v[q]));
            Item* tgt = nullptr;
            for (Item& it : seg[size_t(j)])
                if (it.obj == id) { tgt = &it; break; }
            if (!tgt) {
                seg[size_t(j)].push_back(Item{});
                tgt = &seg[size_t(j)].back();
                tgt->obj = id;
            }
            tgt->mask |= 1;
            tgt->mtx = m;
        }
    }
    // its first frame: the state the template starts from (with its first frame on it), whatever the
    // frames before (submenus included) left (the game replays deltas from frame 0)
    {
        State all, want;
        for (int32_t k = 0; k < nfr; k++) {
            Apply(all, A.frames[size_t(k)].items);
            Apply(all, added[size_t(k)]);
            if (k == f0 - 1) want = all;
        }
        Apply(want, seg[0]);
        State have = all;
        Apply(have, seg[0]);
        std::vector<Item> fix;
        for (const auto& [o, w] : want) {
            const Item f = Difference(o, w, have.count(o) ? have[o] : Item{});
            if (f.mask) fix.push_back(f);
        }
        seg[0].insert(seg[0].end(), fix.begin(), fix.end());
    }
    return Append(buf, cap, std::move(pb), src, copies, added, seg, spec.new_labels, err);
}

bool DrawInFront(uint8_t* buf, size_t size, const char* front, const char* back) {
    Scan scan;
    std::string why;
    if (!ScanStream(buf, size, scan, why)) return false;
    for (const Rep& rep : scan.reps) {
        const auto find = [&](const char* texture) {
            return std::find_if(rep.pictures.begin(), rep.pictures.end(),
                                [&](const Picture& picture) { return picture.texture == texture; });
        };
        const auto hidden = find(front), cover = find(back);
        if (cover == rep.pictures.end() || hidden >= cover) continue;
        std::rotate(buf + hidden->start, buf + hidden->end, buf + cover->end);
        return true;
    }
    return false;
}

}  // namespace sh::menu
