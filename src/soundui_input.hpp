// Button handling for the shared sound pages (host provides closePage()).
static void pagePress(Btn b) {
    rack::Rack& K = gRack;
    if (pg == rack::PG_BROWSE) { browsePress(b); return; }
    if (b == B || b == SELECT) { if (pg == rack::PG_TRIM) { pg = rack::PG_VOICE; return; } closePage(); return; }
    if (pg == rack::PG_VOICE) {
#ifdef ORCA_BANK
        if (b == A && held[L2]) { if (K.vch[pv] >= 0) voiceSaveBox(pv); else toast("NOTHING TO SAVE - CHANNEL IS EMPTY"); return; }      // L2 + A: save this channel's sound to the user bank (name box)
#endif
        auto cols = chanCols(pv); auto head = chanHead(pv); int nh = (int)head.size(); if (phead >= nh) phead = nh - 1;
        int nc = (int)cols.size(); if (pcol >= nc || cols[pcol].empty()) pcol = 0; int n = std::max(1, (int)cols[pcol].size());
        if (b == UP) { if (phead >= 0) phead = std::max(0, phead - 1); else if (prow > 0) prow--; else phead = nh - 1; }
        else if (b == DOWN) { if (phead >= 0) { if (phead < nh - 1) phead++; else if (!cols[pcol].empty()) { phead = -1; prow = 0; } } else prow = std::min(prow + 1, n - 1); }
        else if (b == LEFT || b == RIGHT) {
            int d = b == RIGHT ? 1 : -1;
            if (phead >= 0) { if (held[A] || head[phead].act) { lockA(); head[phead].adj(d, held[Y]); unlockA(); } }      // (Y held: the folder and sample rows jump ten at a time)      // the selectors, like the parameters, need A held (so nothing is wiped by accident); the folder/sample rows, where A opens a browser, change directly
            else if (held[A]) { lockA(); cols[pcol][std::min(prow, n - 1)].adj(d, held[Y]); unlockA(); }      // parameters need A held
            else { int c = pcol; for (int t = 0; t < nc; t++) { c = (c + d + nc) % nc; if (!cols[c].empty()) break; } pcol = c; prow = std::min(prow, (int)cols[pcol].size() - 1); }
        }
        else if (b == L1) { pv = (pv + 15) & 15; prow = 0; pcol = 0; cwin = 0; phead = 0; } else if (b == R1) { pv = (pv + 1) & 15; prow = 0; pcol = 0; cwin = 0; phead = 0; }
        else if (b == A && phead >= 0 && head[phead].act) head[phead].act();      // a selector with a browser behind it (FOLDER, SAMPLE): A opens it
        else if (b == A && phead < 0 && !cols[pcol].empty() && cols[pcol][std::min(prow, n - 1)].act) cols[pcol][std::min(prow, n - 1)].act();      // a row with an action: A does it
        else if (b == X) { mcur = pv; pg = rack::PG_MIX; }
        else if (b == R2 && pv == rack::ETHA_CH) { pg = rack::PG_ETHA; prow = 0; }
    } else if (pg == rack::PG_MIX) {
        if (b == L1) mpar = (mpar + 3) % 4; else if (b == R1) mpar = (mpar + 1) % 4;
        else if (b == LEFT) mcur = (mcur + 19) % 20; else if (b == RIGHT) mcur = (mcur + 1) % 20;
        else if ((b == UP || b == DOWN) && (held[L2] || held[R2])) { lockA(); if (held[L2]) K.setOct(K.octLo, K.octHi + (b == UP ? 1 : -1)); else K.setOct(K.octLo + (b == UP ? 1 : -1), K.octHi); unlockA(); }      // L2 + UP/DOWN: highest octave, R2 + UP/DOWN: lowest
        else if (b == UP || b == DOWN) { if (mcur >= 16 || mpar == 0 || K.vch[mcur] >= 0) { lockA(); float* t = mixTarget(mcur); *t = std::max(0.f, std::min(1.f, *t + (b == UP ? 1 : -1) * (held[Y] ? 0.01f : 0.05f))); K.applyMix(); unlockA(); } }
        else if (mcur < 16 && b == A) { lockA(); K.chMute[mcur] = !K.chMute[mcur]; if (K.chMute[mcur]) K.cc(mcur, 99, 0); K.applyMix(); unlockA(); }
        else if (mcur < 16 && b == X) { lockA(); K.chSolo[mcur] = !K.chSolo[mcur]; K.applyMix(); unlockA(); }
        else if (mcur < 16 && b == Y) { pv = mcur; prow = 0; pcol = 0; phead = 0; pg = rack::PG_VOICE; }
        else if (b == R2 && mcur == rack::ETHA_CH) { pg = rack::PG_ETHA; prow = 0; }
    } else if (pg == rack::PG_TRIM) {
        lam::Instrument& in = K.e.bank[pv]; float step = held[Y] ? 0.001f : (held[R1] ? 0.05f : 0.01f);
        if (b == UP || b == DOWN) trimSel ^= 1;
        else if (b == LEFT || b == RIGHT) { float d = (b == RIGHT ? 1 : -1) * step; lockA(); float st = std::max(0.f, std::min(0.999f, in.p[1])), en = std::min(1.f, st + std::max(0.002f, in.p[2]));
            if (trimSel == 0) { st = std::max(0.f, std::min(en - 0.002f, st + d)); } else { en = std::max(st + 0.002f, std::min(1.f, en + d)); }
            in.p[1] = st; in.p[2] = en - st; unlockA(); }
    } else if (pg == rack::PG_ETHA) {
        auto rows = ethaRows(); int n = (int)rows.size();
        if (b == UP) prow = (prow + n - 1) % n; else if (b == DOWN) prow = (prow + 1) % n;
        else if (b == LEFT || b == RIGHT) { lockA(); rows[std::min(prow, n - 1)].adj(b == RIGHT ? 1 : -1, held[Y]); unlockA(); }
    }
}
