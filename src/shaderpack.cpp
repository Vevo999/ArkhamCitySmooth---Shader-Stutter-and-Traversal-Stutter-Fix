#include "shaderpack.h"
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <unordered_map>

static uint32_t U32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }

// ---------------------------------------------------------------- LZO1X
static bool UnLzo(const uint8_t* ip, size_t n, uint8_t* const out, size_t outSize) {
    const uint8_t* const end = ip + n;
    uint8_t* op = out;
    uint8_t* const oend = out + outSize;
    // Length continued over zero bytes. Fails (0) at the end of the input.
    auto longLen = [&](size_t base) -> size_t {
        size_t l = 0;
        while (ip < end && *ip == 0) { l += 255; ip++; }
        return ip < end ? l + base + *ip++ : 0;
    };
    auto literals = [&](size_t l) {
        if (l > (size_t)(end - ip) || l > (size_t)(oend - op)) return false;
        memcpy(op, ip, l); op += l; ip += l;
        return true;
    };
    auto match = [&](size_t dist, size_t l) {
        if (dist == 0 || dist > (size_t)(op - out) || l > (size_t)(oend - op)) return false;
        for (const uint8_t* m = op - dist; l; l--) *op++ = *m++;
        return true;
    };
    // state: literals copied just before the next instruction (4 = a long run)
    unsigned state = 0;
    if (ip < end && *ip > 17) {
        size_t l = *ip++ - 17;
        if (!literals(l)) return false;
        state = l < 4 ? (unsigned)l : 4;
    }
    while (ip < end) {
        unsigned t = *ip++;
        size_t len, dist;
        unsigned next;
        if (t < 16) {
            if (state == 0) {
                len = t ? t + 3 : longLen(18);
                if (!len || !literals(len)) return false;
                state = 4;
                continue;
            }
            if (ip >= end) return false;
            next = t & 3;
            dist = (t >> 2) + ((size_t)*ip++ << 2) + 1;
            len = 2;
            if (state == 4) { dist += 2048; len = 3; }
        } else if (t >= 64) {
            if (ip >= end) return false;
            next = t & 3;
            dist = ((t >> 2) & 7) + ((size_t)*ip++ << 3) + 1;
            len = (t >> 5) + 1;
        } else {
            bool mid = t >= 32;
            unsigned mask = mid ? 31 : 7;
            len = (t & mask) ? (t & mask) + 2 : longLen(mask + 2);
            if (!len || end - ip < 2) return false;
            unsigned d = ip[0] | ip[1] << 8; ip += 2;
            next = d & 3;
            dist = d >> 2;
            if (mid) dist += 1;
            else {
                dist += (size_t)(t & 8) << 11;
                if (dist == 0) return op == oend;      // end marker
                dist += 16384;
            }
        }
        if (!match(dist, len) || !literals(next)) return false;
        state = next;
    }
    return false;
}

size_t UnpackPackage(const uint8_t* d, size_t n, const std::function<uint8_t*(size_t)>& alloc) {
    // The chunk table sits in the summary: flags (2 = LZO), count, then
    // {uncompressed offset, uncompressed size, compressed offset, compressed size}.
    for (size_t o = 8; o + 24 < n && o < 4096; o++) {
        if (U32(d + o) != 2) continue;
        uint32_t cnt = U32(d + o + 4);
        if (cnt == 0 || cnt > 4096 || o + 8 + 16ull * cnt > n) continue;
        const uint8_t* t = d + o + 8;
        bool ok = true;
        for (uint32_t i = 0; i < cnt && ok; i++, t += 16) {
            ok = (uint64_t)U32(t + 8) + U32(t + 12) <= n && U32(t + 4) != 0;
            if (i) ok = ok && U32(t) == U32(t - 16) + U32(t - 12) && U32(t + 8) == U32(t - 8) + U32(t - 4);
            ok = ok && U32(d + U32(t + 8)) == 0x9E2A83C1;
        }
        if (!ok) continue;
        size_t total = (size_t)U32(t - 16) + U32(t - 12);
        uint8_t* out = alloc(total);
        if (!out) return 0;
        t = d + o + 8;
        memset(out, 0, U32(t));
        for (uint32_t i = 0; i < cnt; i++, t += 16) {
            const uint8_t* p = d + U32(t + 8);
            const uint8_t* const pe = p + U32(t + 12);
            uint32_t block = U32(p + 4), us = U32(p + 12);
            if (!block || us != U32(t + 4)) return 0;
            size_t blocks = (us + (size_t)block - 1) / block;
            if ((size_t)(pe - p) < 16 + 8 * blocks) return 0;
            const uint8_t* src = p + 16 + 8 * blocks;
            uint8_t* w = out + U32(t);
            for (size_t b = 0; b < blocks; b++) {
                uint32_t c = U32(p + 16 + 8 * b), u = U32(p + 20 + 8 * b);
                if (c > (size_t)(pe - src) || u > (size_t)(out + total - w) || !UnLzo(src, c, w, u)) return 0;
                src += c; w += u;
            }
        }
        return total;
    }
    return 0;
}

// ---------------------------------------------------------------- LZ4 block
// Returns the number of input bytes used, or 0.
static size_t UnLz4(const uint8_t* s, size_t n, uint8_t* o, size_t on) {
    const uint8_t *p = s, *e = s + n;
    uint8_t *w = o, *we = o + on;
    auto more = [&](size_t& l) {
        uint8_t b;
        do { if (p >= e) return false; b = *p++; l += b; } while (b == 255);
        return true;
    };
    while (p < e) {
        unsigned t = *p++;
        size_t l = t >> 4;
        if (l == 15 && !more(l)) return 0;
        if (l > (size_t)(we - w) || l > (size_t)(e - p)) return 0;
        memcpy(w, p, l); w += l; p += l;
        if (w == we) return p - s;
        if (e - p < 2) return 0;
        size_t dist = p[0] | p[1] << 8; p += 2;
        size_t m = t & 15;
        if (m == 15 && !more(m)) return 0;
        m += 4;
        if (!dist || dist > (size_t)(w - o) || m > (size_t)(we - w)) return 0;
        for (const uint8_t* q = w - dist; m; m--) *w++ = *q++;
    }
    return 0;
}

// ---------------------------------------------------------------- DXBC
const uint8_t* FindChunk(const uint8_t* d, size_t n, const char* tag, uint32_t& size) {
    if (n < 32) return nullptr;
    uint32_t cnt = U32(d + 28);
    if (cnt > 64 || 32 + 4 * (size_t)cnt > n) return nullptr;
    for (uint32_t i = 0; i < cnt; i++) {
        uint32_t q = U32(d + 32 + 4 * i);
        if (q > n - 8) return nullptr;
        size = U32(d + q + 4);
        if (!memcmp(d + q, tag, 4)) return size <= n - q - 8 ? d + q + 8 : nullptr;
    }
    return nullptr;
}

static int Stage(const uint8_t* d, size_t n) {
    uint32_t s;
    const uint8_t* c = FindChunk(d, n, "SHEX", s);
    if (!c) c = FindChunk(d, n, "SHDR", s);
    if (!c || s < 8) return -1;
    unsigned t = U32(c) >> 16;
    return t <= 5 ? (int)t : -1;
}

// Signature text without the "used" masks, which differ between two stages that match.
static std::string Signature(const uint8_t* d, size_t n, const char* tag) {
    uint32_t s;
    const uint8_t* c = FindChunk(d, n, tag, s);
    if (!c || s < 8) return std::string();
    std::string r((const char*)c, s);
    uint32_t cnt = U32(c);
    for (uint32_t i = 0; i < cnt && 8 + 24 * (size_t)(i + 1) <= s; i++) r[8 + 24 * i + 21] = 0;
    return r;
}

void IndexShaders(const uint8_t* d, size_t n, ShaderIndex& out) {
    struct Seen { uint32_t index; uint8_t stage; std::string in, outSig; };
    std::vector<Seen> order;
    std::unordered_map<std::string, uint32_t> ids;
    std::vector<uint8_t> o;
    if (n < 64) return;
    for (size_t i = 24; i + 32 < n; i++) {
        const uint8_t* q = (const uint8_t*)memchr(d + i, 'D', n - 32 - i);
        if (!q) break;
        i = q - d;
        if (memcmp(q, "DXBC", 4)) continue;
        ShaderRef r = {};
        const uint8_t* body = nullptr;      // a shader stored as is has its size right before it
        uint32_t size = U32(q + 24);
        if (U32(q - 4) == size && U32(q + 20) == 1 && size >= 32 && size <= n - i) {
            r.offset = (uint32_t)i; r.stored = r.size = size;
            body = q;
        } else {
            // The match is inside an LZ4 block: one token, up to two length bytes, then "DXBC".
            for (size_t h = 1; h <= 3 && !body; h++) {
                size_t b = i - h;
                uint32_t us = U32(d + b - 8);
                if (us < 32 || us > 4u << 20) continue;
                o.resize(us);
                size_t used = UnLz4(d + b, n - b, o.data(), us);
                if (!used || memcmp(o.data(), "DXBC", 4) || U32(&o[24]) != us) continue;
                r.offset = (uint32_t)b; r.stored = (uint32_t)used; r.size = us; r.compressed = 1;
                body = o.data();
            }
        }
        if (!body) continue;
        int stage = Stage(body, r.size);
        if (stage < 0) continue;
        r.stage = (uint8_t)stage;
        out.found++;
        auto it = ids.emplace(std::string((const char*)body + 4, 16), (uint32_t)out.shaders.size());
        if (it.second) {
            size_t at = out.blobs.size();
            out.blobs.insert(out.blobs.end(), d + r.offset, d + r.offset + r.stored);
            r.offset = (uint32_t)at;
            out.shaders.push_back(r);
        }
        Seen s = {it.first->second, r.stage, {}, {}};
        if (stage == 3 || stage == 4) s.in = Signature(body, r.size, "ISGN");
        if (stage == 1 || stage == 3) s.outSig = Signature(body, r.size, "OSGN");
        order.push_back(std::move(s));
        i = (r.compressed ? (size_t)(i + r.stored - 4) : i + r.size - 1);
    }
    // Vertex, hull and domain shaders of one material are stored next to each
    // other, and the signatures tell which of them fit together.
    std::set<std::vector<uint32_t>> known;
    for (size_t k = 0; k < order.size(); k++) {
        if (order[k].stage != 3) continue;
        for (size_t v = k > 7 ? k - 7 : 0; v < k + 8 && v < order.size(); v++) {
            if (order[v].stage != 1 || order[v].outSig != order[k].in) continue;
            for (size_t s = k > 2 ? k - 2 : 0; s < k + 3 && s < order.size(); s++) {
                if (order[s].stage != 4 || order[s].in != order[k].outSig) continue;
                TessSet t = {order[v].index, order[k].index, order[s].index};
                if (known.insert({t.vs, t.hs, t.ds}).second) out.tess.push_back(t);
            }
        }
    }
}

bool ReadShader(const uint8_t* blobs, size_t blobsSize, const ShaderRef& r, std::vector<uint8_t>& out) {
    if ((uint64_t)r.offset + r.stored > blobsSize) return false;
    out.resize(r.size);
    if (r.compressed) return UnLz4(blobs + r.offset, r.stored, out.data(), r.size) != 0;
    memcpy(out.data(), blobs + r.offset, r.size);
    return true;
}
