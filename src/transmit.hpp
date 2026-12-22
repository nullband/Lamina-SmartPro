#pragma once
// ON AIR: sends the synth's sound to an Icecast server as a live source (this is how NULLBAND takes a broadcast).
//   NULLBAND wants: plain HTTP to nullband.org port 8000, mount /live-<token>, user "source", password = the token, MP3 128 kbps 44.1 kHz.
// The audio thread only copies samples into a ring (push). A worker thread encodes them to MP3 and writes them to the socket,
// reconnecting if the connection drops. Without LAME compiled in (HAVE_LAME) the encoder is missing and begin() says so.
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <ctime>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#ifdef HAVE_LAME
#include <lame/lame.h>
#endif

namespace air {

enum State { OFF = 0, CONNECTING = 1, ON_AIR = 2, FAILED = 3 };

static std::string b64(const std::string& s) {
    static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o; int val = 0, bits = -6;
    for (unsigned char c : s) { val = (val << 8) + c; bits += 8; while (bits >= 0) { o += T[(val >> bits) & 63]; bits -= 6; } }
    if (bits > -6) o += T[((val << 8) >> (bits + 8)) & 63];
    while (o.size() % 4) o += '=';
    return o;
}

struct Air {
    // settings (set before begin)
    std::string host = "nullband.org"; int port = 8000; std::string mount, token; std::string name = "Orca handheld";
    std::string tokenUrl = "https://nullband.org/transmit/token";      // used when begin() gets no token: NULLBAND hands one out to anyone who asks
    int inRate = 48000, outRate = 44100, kbps = 128;
    int maxSeconds = 45 * 60;                       // NULLBAND hard-stops a broadcast after 45 minutes
    // state, readable from the UI thread
    std::atomic<int> state{OFF}; std::atomic<long> bytesSent{0}; std::atomic<int> seconds{0}, reconnects{0};
    std::string error;                              // read only when state == FAILED
    std::atomic<bool> on{false};
    void note(const std::string& s) { logf("%s", s.c_str()); }       // lets the app write its own line in the log (e.g. which key stopped the broadcast)
    std::string logPath;                            // events are appended here with the time (air.log), so a cut-out can be explained afterwards

    // ring of interleaved stereo floats, 4 seconds
    std::vector<float> ring; std::atomic<size_t> wpos{0}, rpos{0};
    std::thread th; std::atomic<bool> stopFlag{false};

    // audio thread: never blocks, never allocates
    void push(const float* st, int frames) {
        if (!on.load(std::memory_order_relaxed)) return;
        const size_t cap = ring.size(); size_t w = wpos.load(std::memory_order_relaxed), r = rpos.load(std::memory_order_acquire);
        size_t need = (size_t)frames * 2; if (cap - (w - r) < need) return;        // full: drop this block rather than stall the audio
        for (size_t i = 0; i < need; i++) ring[(w + i) % cap] = st[i];
        wpos.store(w + need, std::memory_order_release);
    }
    size_t avail() const { return wpos.load(std::memory_order_acquire) - rpos.load(std::memory_order_relaxed); }

    bool begin(const std::string& tok, std::string* why = nullptr) {
        if (state.load() == CONNECTING || state.load() == ON_AIR) return true;
        if (th.joinable()) th.join();
#ifndef HAVE_LAME
        if (why) *why = "NO MP3 ENCODER IN THIS BUILD"; error = "no MP3 encoder in this build"; state = FAILED; return false;
#endif
        if (!tok.empty() && tok.size() < 4) { if (why) *why = "TOKEN TOO SHORT"; return false; }
        token = tok; mount = tok.empty() ? "" : "/live-" + tok; ring.assign((size_t)inRate * 2 * 4, 0.f); wpos = 0; rpos = 0; bytesSent = 0; seconds = 0; reconnects = 0; error.clear();
        stopFlag = false; state = CONNECTING; on = true; th = std::thread([this] { run(); }); return true;
    }
    void end() { stopFlag = true; on = false; if (th.joinable()) th.join(); if (state.load() != FAILED) state = OFF; }
    ~Air() { end(); }

private:
    void logf(const char* fmt, ...) {
        if (logPath.empty()) return;
        FILE* f = fopen(logPath.c_str(), "a"); if (!f) return;
        time_t now = time(nullptr); struct tm tmv; localtime_r(&now, &tmv); char ts[16]; strftime(ts, sizeof ts, "%H:%M:%S", &tmv);
        fprintf(f, "%s  ", ts); va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap); fputc('\n', f); fclose(f);
    }
    static void powerSave(bool onOff) { int rc = system(onOff ? "iw dev wlan0 set power_save on >/dev/null 2>&1" : "iw dev wlan0 set power_save off >/dev/null 2>&1"); (void)rc; }
    bool backoff(int n) {                           // wait 2, 4, 6 ... 15 s between attempts; give up after 40 attempts (about 8 minutes)
        if (n > 40) return false;
        int ms = std::min(15, 2 * n) * 1000;
        for (int i = 0; i < ms / 100 && !stopFlag.load(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        return !stopFlag.load();
    }
    // asks the server for a broadcast token (uses the device's own curl; the URL is fixed, nothing typed is put on the command line)
    bool fetchToken() {
        std::string cmd = "curl -s -m 8 -A orca-handheld '" + tokenUrl + "' 2>/dev/null";
        FILE* f = popen(cmd.c_str(), "r"); if (!f) { error = "no curl on this device"; return false; }
        std::string out; char b[256]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0 && out.size() < 4096) out.append(b, n);
        pclose(f);
        size_t k = out.find("\"token\""); if (k == std::string::npos) { error = "no token from server"; return false; }
        k = out.find('"', k + 7); if (k == std::string::npos) { error = "bad token reply"; return false; }
        size_t e = out.find('"', k + 1); if (e == std::string::npos) { error = "bad token reply"; return false; }
        std::string tk = out.substr(k + 1, e - k - 1);
        if (tk.size() < 4 || tk.size() > 40) { error = "bad token reply"; return false; }
        for (char c : tk) if (!(isalnum((unsigned char)c) || c == '-')) { error = "bad token reply"; return false; }
        token = tk; mount = "/live-" + tk; return true;
    }
    int connectTo() {
        struct addrinfo hints{}, *res = nullptr; hints.ai_socktype = SOCK_STREAM; hints.ai_family = AF_UNSPEC;
        char ps[16]; snprintf(ps, sizeof ps, "%d", port);
        if (getaddrinfo(host.c_str(), ps, &hints, &res) != 0 || !res) { error = "cannot find " + host; return -1; }
        int fd = -1;
        for (struct addrinfo* a = res; a; a = a->ai_next) {
            fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol); if (fd < 0) continue;
            int fl = fcntl(fd, F_GETFL, 0); fcntl(fd, F_SETFL, fl | O_NONBLOCK);
            int rc = connect(fd, a->ai_addr, a->ai_addrlen);
            if (rc != 0 && errno == EINPROGRESS) {
                struct pollfd p{fd, POLLOUT, 0}; if (poll(&p, 1, 8000) == 1) { int e = 0; socklen_t l = sizeof e; getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &l); rc = e ? -1 : 0; } else rc = -1;
            }
            if (rc == 0) { fcntl(fd, F_SETFL, fl); break; }
            close(fd); fd = -1;
        }
        freeaddrinfo(res);
        if (fd < 0) { error = "cannot reach " + host; return -1; }
        int one = 1; setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
#ifdef SO_NOSIGPIPE
        setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
        struct timeval tv{15, 0}; setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv); setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        return fd;
    }
    static bool sendAll(int fd, const char* d, size_t n) {
        while (n) {
            ssize_t k = send(fd, d, n,
#ifdef MSG_NOSIGNAL
                MSG_NOSIGNAL
#else
                0
#endif
            );
            if (k <= 0) return false; d += k; n -= (size_t)k;
        }
        return true;
    }
    // returns 1 = streaming, 0 = try again later, -1 = refused for good (wrong token)
    int handshake(int fd) {
        std::string req = "PUT " + mount + " HTTP/1.1\r\nHost: " + host + ":" + std::to_string(port) + "\r\nAuthorization: Basic " + b64("source:" + token) +
            "\r\nUser-Agent: orca-handheld\r\nContent-Type: audio/mpeg\r\nIce-Name: " + name + "\r\nIce-Public: 0\r\nIce-Audio-Info: ice-samplerate=" + std::to_string(outRate) +
            ";ice-bitrate=" + std::to_string(kbps) + ";ice-channels=2\r\nExpect: 100-continue\r\n\r\n";
        if (!sendAll(fd, req.data(), req.size())) { error = "connection dropped"; return 0; }
        char buf[512]; ssize_t n = recv(fd, buf, sizeof buf - 1, 0);
        if (n <= 0) { error = "no answer from server"; return 0; }
        buf[n] = 0; std::string r(buf);
        if (r.find(" 100 ") != std::string::npos || r.find(" 200 ") != std::string::npos) return 1;
        if (r.find(" 401 ") != std::string::npos || r.find(" 403 ") != std::string::npos) { error = "token refused"; return -1; }
        error = "server said no: " + r.substr(0, r.find("\r\n")); return 0;
    }

    void run() {
#ifdef HAVE_LAME
        if (!logPath.empty()) { FILE* f = fopen(logPath.c_str(), "w"); if (f) fclose(f); }   // a fresh log for each broadcast
        const bool autoTok = token.empty();
        logf("begin: %s:%d, %s", host.c_str(), port, autoTok ? "automatic token" : "typed token");
        powerSave(false);
        lame_t lm = lame_init();
        lame_set_in_samplerate(lm, inRate); lame_set_out_samplerate(lm, outRate); lame_set_num_channels(lm, 2); lame_set_mode(lm, JOINT_STEREO);
        lame_set_brate(lm, kbps); lame_set_VBR(lm, vbr_off); lame_set_quality(lm, 5); lame_set_bWriteVbrTag(lm, 0);
        auto fail = [&](const std::string& why) { error = why; logf("STOPPED: %s", why.c_str()); lame_close(lm); powerSave(true); state = FAILED; on = false; };
        if (lame_init_params(lm) < 0) { fail("encoder failed to start"); return; }
        const int CH = 1152 * 4; std::vector<float> pcm((size_t)CH * 2); std::vector<unsigned char> mp3((size_t)(1.25 * CH + 7200));
        auto t0 = std::chrono::steady_clock::now(); int fd = -1, tries = 0; long sentThisConn = 0;
        while (!stopFlag.load()) {
            int secs = (int)std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - t0).count(); seconds = secs;
            if (secs >= maxSeconds) { logf("45 minute limit reached"); error = "45 minute limit reached"; break; }
            if (fd < 0) {
                state = CONNECTING;
                if (token.empty() && !fetchToken()) { logf("token fetch failed: %s", error.c_str()); if (!backoff(++tries)) { if (!stopFlag.load()) { fail("could not get a token: " + error); return; } break; } continue; }
                if (!token.empty() && autoTok && mount.empty()) mount = "/live-" + token;
                fd = connectTo();
                if (fd < 0) { logf("cannot connect: %s", error.c_str()); if (!backoff(++tries)) { if (!stopFlag.load()) { fail("cannot reach " + host); return; } break; } continue; }
                int h = handshake(fd);
                if (h == 1) { state = ON_AIR; tries = 0; sentThisConn = 0; rpos.store(wpos.load()); logf("ON AIR on %s", mount.c_str()); }
                else {
                    close(fd); fd = -1; logf("handshake failed (%s)", error.c_str());
                    if (h < 0) { if (autoTok) { token.clear(); mount.clear(); logf("token refused: asking for a new one"); } else { fail("token refused (a token works only once)"); return; } }
                    if (!backoff(++tries)) { if (!stopFlag.load()) { fail(error); return; } break; }
                    continue;
                }
            }
            if (avail() < (size_t)CH * 2) { std::this_thread::sleep_for(std::chrono::milliseconds(10)); continue; }
            size_t r = rpos.load(std::memory_order_relaxed), cap = ring.size();
            for (size_t i = 0; i < (size_t)CH * 2; i++) pcm[i] = ring[(r + i) % cap];
            rpos.store(r + (size_t)CH * 2, std::memory_order_release);
            int n = lame_encode_buffer_interleaved_ieee_float(lm, pcm.data(), CH, mp3.data(), (int)mp3.size());
            if (n > 0) {
                if (!sendAll(fd, (const char*)mp3.data(), (size_t)n)) {
                    int e = errno; logf("SEND FAILED after %ld bytes on this connection (errno %d: %s)", sentThisConn, e, strerror(e));
                    close(fd); fd = -1; error = "connection dropped"; reconnects++;
                    token.clear(); mount.clear(); if (!autoTok) { fail("connection dropped (typed tokens work once)"); return; }   // NULLBAND tokens work once, so a new one is fetched for the retry
                    tries = 0; continue;
                }
                bytesSent += n; sentThisConn += n;
            }
        }
        if (fd >= 0) close(fd);
        lame_close(lm); powerSave(true);
        logf("%s", stopFlag.load() ? "stopped by the user" : "ended");
        if (state.load() != FAILED) state = error == "45 minute limit reached" ? FAILED : OFF;
        on = false;
#endif
    }
};

}  // namespace air
