// Memory model answering Vahini's request/grant master port.
//
// Back-pressure: each request waits a random 0..gnt_max cycles for mem_gnt.
// Latency: each granted request gets its mem_rvalid a random 1..lat_max
// cycles later. One address can be made to return mem_err.
// All randomness comes from one seeded generator, so a seed reproduces a
// run exactly.
//
// It also checks the protocol (spec C9): while mem_req is high and not yet
// granted, address/we/wdata/be must not change; addresses must be
// word-aligned; at most one request may be outstanding.
#pragma once

#include <cstdint>
#include <cstdio>
#include <deque>
#include <random>
#include <string>
#include <vector>

struct MemRequest {           // what the DUT drives during one cycle
    bool req = false;
    bool we = false;
    uint32_t addr = 0;
    uint32_t wdata = 0;
    uint32_t be = 0;
};

class MemModel {
  public:
    MemModel(uint32_t base, uint32_t size) : base_(base), mem_(size, 0) {}

    void configure(uint32_t seed, int gnt_max, int lat_max) {
        rng_.seed(seed);
        gnt_max_ = gnt_max;
        lat_max_ = lat_max;
    }
    void set_error_addr(uint32_t addr, bool enable) { err_addr_ = addr & ~3u; err_en_ = enable; }
    void reset() { resp_.clear(); gnt_wait_ = -1; held_ = MemRequest(); stalled_ = false; }

    uint32_t base() const { return base_; }
    uint32_t size() const { return (uint32_t)mem_.size(); }
    bool in_range(uint32_t addr, uint32_t n) const {
        return addr >= base_ && n <= size() && addr - base_ <= size() - n;
    }
    uint8_t *backdoor(uint32_t addr) { return &mem_[addr - base_]; }

    // Before the rising edge: decide this cycle's mem_gnt and mem_rvalid.
    void drive(const MemRequest &r, uint64_t now, bool &gnt, bool &rvalid,
               uint32_t &rdata, bool &err) {
        rvalid = false;
        err = false;
        rdata = 0xBADC0DE5u;   // garbage when not valid: catches sampling without rvalid
        if (!resp_.empty() && resp_.front().due <= now) {
            rvalid = true;
            rdata = resp_.front().rdata;
            err = resp_.front().err;
        }
        gnt = false;
        if (r.req) {
            if (gnt_wait_ < 0)
                gnt_wait_ = pick(0, gnt_max_);
            gnt = (gnt_wait_ == 0);
        }
    }

    // At the rising edge: consume the response, accept a granted request.
    // Returns an error message on a protocol violation, else empty.
    std::string commit(const MemRequest &r, bool gnt, bool rvalid, uint64_t now) {
        if (rvalid)
            resp_.pop_front();
        if (stalled_ && r.req &&
            (r.addr != held_.addr || r.we != held_.we || r.wdata != held_.wdata || r.be != held_.be))
            return "request changed while waiting for grant";
        if (stalled_ && !r.req)
            return "request dropped before grant";
        if (!r.req) {
            stalled_ = false;
            return "";
        }
        if (r.addr & 3u)
            return "misaligned address";
        if (r.be != 0xFu)
            return "byte enables not 4'b1111";
        if (!gnt) {
            stalled_ = true;
            held_ = r;
            gnt_wait_--;
            return "";
        }
        stalled_ = false;
        gnt_wait_ = -1;
        if (!resp_.empty())
            return "second request granted while a response is outstanding";
        Resp resp;
        resp.due = now + (uint64_t)pick(1, lat_max_);
        resp.err = (err_en_ && r.addr == err_addr_) || !in_range(r.addr, 4);
        resp.rdata = 0;
        if (!resp.err) {
            uint8_t *p = backdoor(r.addr);
            if (r.we) {
                for (int i = 0; i < 4; i++)
                    p[i] = (uint8_t)(r.wdata >> (8 * i));   // little-endian
            } else {
                resp.rdata = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                             ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
            }
        }
        resp_.push_back(resp);
        return "";
    }

  private:
    struct Resp { uint64_t due; bool err; uint32_t rdata; };
    int pick(int lo, int hi) { return lo + (int)(rng_() % (uint32_t)(hi - lo + 1)); }

    uint32_t base_;
    std::vector<uint8_t> mem_;
    std::mt19937 rng_{1};
    int gnt_max_ = 0, lat_max_ = 1;
    int gnt_wait_ = -1;
    std::deque<Resp> resp_;
    uint32_t err_addr_ = 0;
    bool err_en_ = false;
    MemRequest held_;
    bool stalled_ = false;
};
