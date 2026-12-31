        {
            if (setup_done) ([&]{ // IIFE: a 'return' in here must skip only this block, never kill PicoMain
                // STEP 1: aim modules removed (spatial aimbot deleted).

                // STEP 2: NOW, insert your NEW code block right here.
                // The variables declared in this new block will be local to this
                // if-statement's scope in PicoMain. They will not conflict with
                // identically named local variables inside PerformAimbotLogic().
                // This new code assumes all its dependencies (globals, offsets,
                // helper functions like ReadZ, DrawSmoothCircle, types like Vector2)
                // are available in your project.

                // ===== YOUR NEW CODE BLOCK PROVIDED IN THE LAST PROMPT STARTS HERE =====
                RECT rect; // This 'rect' is new and local to this specific if-block in PicoMain
                GetWindowRect(hdPlayerWindow, &rect);
                int x = rect.left;
                int y = rect.top;
                int width = rect.right - rect.left;
                int height = rect.bottom - rect.top;
                // v49: a minimized/resizing window reports a degenerate rect (seen live: 126x0 for ~30 s).
                // Never project or publish with it: keep the last good size so WorldToScreen and the
                // aim worker's on-screen test stay valid while the window is tucked away. If no good
                // size was ever seen, the tick is skipped without touching the front frame.
                const int rawW = width, rawH = height;
                static int lastGoodW = 0, lastGoodH = 0;
                const bool rectBad = (width < 64 || height < 64);
                if (!rectBad) { lastGoodW = width; lastGoodH = height; }
                else if (lastGoodW >= 64 && lastGoodH >= 64) { width = lastGoodW; height = lastGoodH; }
                const bool rectOk = (width >= 64 && height >= 64);
                Vector2 screenCenter = Vector2(x + width / 2, y + height / 2); // Assumes Vector2 is defined in your project

                // Zero-init every step: a failed ReadZ used to leave stack junk here, and each later
                // read chased that junk. A last-good window keeps one missed frame from blinking the ESP.
                uintptr_t baseGameFacade = 0, gameFacade = 0, staticGameFacade = 0, currentGame = 0;
                uintptr_t currentMatch = 0, localPlayer = 0;
                // v120d: the facade/match chain is structure, not content -> strict reads only.
                // The stale-phys fallback of ReadZ returned the PREVIOUS match's pointer when a
                // transient VMM miss hit in the middle of a match: currentMatch flapped between
                // two matches, localPlayer flapped to 0 (spectate on/off every tick), the team
                // and training-epoch caches reset on every flap and the ESP rolled with a stale
                // dictionary / stale camera = boxes everywhere, flicker and self drawn as enemy.
                bool chainOk =
                    ReadZStrict(Il2Cpp + InitBase, baseGameFacade) && baseGameFacade &&
                    ReadZStrict(baseGameFacade, gameFacade) && gameFacade &&
                    ReadZStrict(gameFacade + StaticClass, staticGameFacade) && staticGameFacade &&
                    ReadZStrict(staticGameFacade, currentGame) && currentGame &&
                    ReadZStrict(currentGame + CurrentMatch, currentMatch) && currentMatch;
                const bool lpRead = chainOk && ReadZStrict(currentMatch + LocalPlayer, localPlayer); // 0 while dead/spectating
                // v174: THE mid-match bug. While the local player is dead the game leaves a small
                // non-pointer value in LocalPlayer instead of 0 (v173 log: 0xE, 0xC5, 0x1000101,
                // 0x1010101). The chain sanity below rejected it -> chSane false -> chainFail 145/s,
                // espSlots.clear() + publishEmptyAim() for the WHOLE death (3-4 min in the log,
                // 09:55:47-09:59:15: chainFail 30050) -> ESP and aimbot dead "mid match". Normalise any
                // non-pointer to 0 = the same no-local-player state as spectating, so the chain is
                // accepted and the cached-camera branch keeps drawing.
                if (lpRead && localPlayer != 0 && (localPlayer < 0x10000 || (localPlayer & 3) != 0))
                    localPlayer = 0;
                static DWORD badSince = 0;
                static bool wasBad = false;
                static std::vector<std::pair<uintptr_t, uint32_t>> espSlots; // (entity, key)
                static uintptr_t espSlotsMatch = 0;
                DWORD chainNow = GetTickCount();
                if (chainOk) {
                    if (wasBad) { wasBad = false; FFLog("chain recovered after %ums", chainNow - badSince); }
                } else if (!wasBad) { wasBad = true; badSince = chainNow; }
                {   // heartbeat: does the ESP block run, and what does the DLL see?
                    static DWORD hb = 0; DWORD nw = GetTickCount();
                    if (nw - hb > 3000) { hb = nw; FFLog("esp tick ok=%d bGF=%llX gF=%llX sGF=%llX cg=%llX match=%llX lp=%llX", (int)chainOk, (unsigned long long)baseGameFacade, (unsigned long long)gameFacade, (unsigned long long)staticGameFacade, (unsigned long long)currentGame, (unsigned long long)currentMatch, (unsigned long long)localPlayer); }
                }
                {   // Game restarted inside the emulator: the injected DLL outlives Free Fire but its
                    // cached il2cpp base/CR3 are stale (all reads become zero). Re-resolve in the background.
                    static DWORD zeroSince = 0, lastTry = 0;
                    DWORD tn = GetTickCount();
                    if (!chainOk && baseGameFacade == 0) {
                        if (!zeroSince) zeroSince = tn;
                        if (tn - zeroSince > 3000 && tn - lastTry > 8000) {
                            lastTry = tn;
                            std::thread([]() {
                                if (RefreshIl2CppZ()) FFLog("reattach: ok Il2Cpp=%p", (void*)Il2Cpp);
                                else FFLog("reattach: il2cpp not mapped yet");
                            }).detach();
                        }
                    } else zeroSince = 0;
                }
                // --- aimbot spatial + : config init (once) + 2 s hot reload -------
                {
                    static bool aimInit = false; static DWORD aimCfgAt = 0; DWORD an = GetTickCount();
                    if (!aimInit) {
                        aimInit = true;
                        if (FFIniPath[0]) aimx::LoadFromIni(FFIniPath);
                        aimx::Start();
                        FFLog("aim+ started cfg mode=%d dry=%d fov=%.1f", aimx::Get().mode, aimx::Get().dryRun, aimx::Get().fovDeg);
                    } else if (aimInit && an - aimCfgAt > 2000) { aimCfgAt = an; if (FFIniPath[0]) aimx::LoadFromIni(FFIniPath); }
                }
                // v49 diag: per-branch early-return counters, one line per second with the rect in use.
                static unsigned dChainFail = 0, dLpFail = 0, dMainTfFail = 0, dVpFail = 0, dCamRej = 0, dDerRej = 0, dRectBad = 0, dChainHold = 0;
                static unsigned dMainTfPtr = 0, dMainTfPos = 0, dMainTfFixed = 0;
                static unsigned dConvPrev = 0, dPhysPrev = 0, dGcPrev = 0, dStalePrev = 0;
                static unsigned dVpReadPrev = 0, dVpUnstPrev = 0, dVpNfPrev = 0, dVpWrPrev = 0;   // v174: vp fail reasons
                static DWORD dLogAt = 0;
                {
                    DWORD dn = GetTickCount();
                    if (dLogAt == 0) dLogAt = dn;
                    if (rectBad) ++dRectBad;
                    if (dn - dLogAt >= 1000) {
                        unsigned cv = gRzConvFail.load(), pf = gRzPhysFail.load(), gc = gRzGcOk.load(), st = gRzStale.load();
                        unsigned vr = gVpFailRead.load(), vu = gVpFailUnstable.load(), vn = gVpFailNonFin.load(), vw = gVpFailWrow.load();
                        FFLog("esp early 1s: chainFail=%u lpFail=%u mainTfFail=%u viewProjFail=%u camPVReject=%u derivedReject=%u rectBad=%u w=%d h=%d raw=%dx%d mainPtr=%u mainPos=%u mainFixed=%u convF=%u physF=%u gcOk=%u stale=%u chainHold=%u vpRead=%u vpUnst=%u vpNf=%u vpWrow=%u",
                              dChainFail, dLpFail, dMainTfFail, dVpFail, dCamRej, dDerRej, dRectBad, width, height, rawW, rawH,
                              dMainTfPtr, dMainTfPos, dMainTfFixed,
                              cv - dConvPrev, pf - dPhysPrev, gc - dGcPrev, st - dStalePrev, dChainHold,
                              vr - dVpReadPrev, vu - dVpUnstPrev, vn - dVpNfPrev, vw - dVpWrPrev);
                        dConvPrev = cv; dPhysPrev = pf; dGcPrev = gc; dStalePrev = st;
                        dVpReadPrev = vr; dVpUnstPrev = vu; dVpNfPrev = vn; dVpWrPrev = vw;
                        dChainFail = dLpFail = dMainTfFail = dVpFail = dCamRej = dDerRej = dRectBad = 0;
                        dMainTfPtr = dMainTfPos = dMainTfFixed = 0; dChainHold = 0;
                        dLogAt = dn;
                    }
                }
                // v182: the aim frame is produced by aimsnap::SnapshotThread (reference-parity
                // ~2 ms state updater); PicoMain no longer publishes aimx frames.
                // v171x: chain debounce -- root fix for the "after one match" flicker.
                // Live log 09:48-09:51: the SAME tick loop read the LIVE chain
                // (match=79A6D800 lp=7BC21000) and, 7 ms later, an OLD recycled match
                // (match=A6331800 lp=0) -- 123 "esp spectate on/off" flips in 3 min.
                // Every such tick took the spectate path with the stale cached camera,
                // projected the ESP through a garbage matrix and published an EMPTY aim
                // frame, so the aimbot lost its target and the boxes jumped ("flicker").
                // And lp=0x1000101 (unaligned garbage, NOT a pointer) passed the old
                // "lp >= 0x10000" test and burned 145 failed ticks/s for minutes
                // (log: mainTfFail=145 mainPtr=145) -- ESP and aim both dead.
                // Rule: the accepted chain (currentGame, currentMatch, localPlayer) may
                // change only when the SAME new triple is read on two consecutive ticks;
                // a failed read is tolerated for 200 ms with the last good frame kept;
                // only a persistent failure ends the match (empty frame + slot reset).
                static uintptr_t chCg = 0, chMatch = 0, chLp = 0, pendCg = 0, pendMatch = 0, pendLp = 0;
                static int pendCnt = 0; static DWORD chBadSince = 0;
                {
                    const bool lpSane = (localPlayer == 0) || (localPlayer >= 0x10000 && (localPlayer & 3) == 0);
                    const bool chSane = chainOk && lpRead &&
                        currentGame >= 0x10000 && (currentGame & 3) == 0 &&
                        currentMatch >= 0x10000 && (currentMatch & 3) == 0 && lpSane;
                    const DWORD chNow = GetTickCount();
                    if (chSane) {
                        const bool changed = (currentGame != chCg || currentMatch != chMatch || localPlayer != chLp);
                        if (changed && (chCg || chMatch || chLp)) {
                            if (currentGame == pendCg && currentMatch == pendMatch && localPlayer == pendLp) {
                                if (pendCnt < 16) ++pendCnt;
                            } else { pendCg = currentGame; pendMatch = currentMatch; pendLp = localPlayer; pendCnt = 1; }
                            if (pendCnt < 2) { ++dChainHold; return; }   // one-tick glitch: keep the last frame
                        }
                        chCg = currentGame; chMatch = currentMatch; chLp = localPlayer;
                        pendCnt = 0; chBadSince = 0;
                    } else {
                        if (!chBadSince) chBadSince = chNow;
                        if (chNow - chBadSince < 200) { ++dChainHold; return; }  // transient VMM miss: hold the last frame
                        chCg = chMatch = chLp = 0; pendCnt = 0;
                        ++dChainFail; espSlots.clear(); return; // lobby / match over
                    }
                }
                // v72: when the match is valid but LocalPlayer == 0 (dead/spectating),
                // keep the ESP alive via the cached camera.
                static int spectateLogged = 0;
                bool spectating = (localPlayer == 0);

                // v174: No Recoil -- byte-for-byte the OB56 reference path (F_18047a5a0:198-208,
                // flag settings+0x46; blob 0x1a/0x1b/0x1c = 0x474 / 0x58 / 0xC, same on v7a):
                //   weapon = *(localPlayer + 0x474)   [Player.ActiveUISightingWeapon]
                //   P      = *(weapon + 0x58)
                //   if f32[P + 0xC] != 0 -> f32[P + 0xC] = 0.0f   (4-byte write, every tick while on)
                // No firing/key gate and no restore on toggle-off (the reference has none); the
                // write fires once per new weapon object because the value stays 0 afterwards.
                if (pxui::NoRecoil && localPlayer >= 0x10000) {
                    uintptr_t w = 0, p = 0; float f = 0.f;
                    if (ReadZStrict(localPlayer + Weapon, w) && w >= 0x10000 && (w & 3) == 0 &&
                        ReadZStrict(w + WeaponData, p) && p >= 0x10000 && (p & 3) == 0 &&
                        ReadZStrict(p + WeaponRecoil, f) && f != 0.f) {
                        WriteZ<float>(p + WeaponRecoil, 0.f);
                    }
                }
                if ((int)spectating != spectateLogged) {
                    spectateLogged = spectating ? 1 : 0;
                    FFLog("esp spectate %s match=%llX lp=%llX camnat=%llX",
                          spectating ? "on" : "off", (unsigned long long)currentMatch,
                          (unsigned long long)localPlayer, (unsigned long long)CachedCameraNat());
                }

                uintptr_t localPlayerKlass = 0;
                if (!spectating) ReadZ(localPlayer, localPlayerKlass);

                Vector3 mainPos{}; // camera world position (spectating: derived from view matrix)
                uintptr_t mainTransform = 0, followCamera = 0, camera = 0, cameraBase = 0;
                Matrix4x4 viewMatrix = {}; // New local variable, assumes Matrix4x4 defined
                int vpWhy = 0;
                bool vpOk = false;
                // v174: last good camera P*V + position. The camera read misses in short bursts during a
                // match (v173 log, esp early 1s: viewProjFail 130/s for 0.5-10 s) and every miss killed the
                // whole tick (publishEmptyAim + return) -> ESP blinks off and the silent-aim worker loses
                // its target ("flicker"). Hold the last good matrix for a short window instead.
                static Matrix4x4 g_lastVP{}; static Vector3 g_lastPos{}; static DWORD g_lastVpAt = 0; static bool g_haveVp = false;
                const DWORD vpNow = GetTickCount();
                auto holdLastVp = [&](DWORD maxAgeMs) -> bool {
                    if (g_haveVp && (vpNow - g_lastVpAt) <= maxAgeMs) { viewMatrix = g_lastVP; mainPos = g_lastPos; return true; }
                    return false;
                };
                if (spectating) {
                    // v172: v72 fix restored - while localPlayer == 0 (dead / respawn / spectate) rebuild
                    // the camera P*V from the cached camnat so ESP/aim keep working.
                    const uintptr_t camnat = CachedCameraNat();
                    float specV[16] = {};
                    vpOk = camnat && GetViewProjectionFromCamNat(camnat, viewMatrix, specV);
                    if (vpOk) {
                        mainPos.X = -(specV[0]*specV[12] + specV[1]*specV[13] + specV[2]*specV[14]);
                        mainPos.Y = -(specV[4]*specV[12] + specV[5]*specV[13] + specV[6]*specV[14]);
                        mainPos.Z = -(specV[8]*specV[12] + specV[9]*specV[13] + specV[10]*specV[14]);
                        if (!std::isfinite(mainPos.X) || !std::isfinite(mainPos.Y) || !std::isfinite(mainPos.Z)) vpOk = false;
                    }
                    if (!vpOk) {
                        ++dVpFail;
                        if (!holdLastVp(3000)) { espSlots.clear(); return; }
                    }
                } else {
                    ReadZ(localPlayer + MainCameraTransform, mainTransform);
                    bool posOk = mainTransform && GetPosition(mainTransform, mainPos);

                    ReadZ(localPlayer + FollowCamera, followCamera);
                    ReadZ(followCamera + Camera, camera); // 'Camera' is OFFSET MACRO
                    ReadZ(camera + CachedPtrOff(), cameraBase);

                    // v172: back to the working v7a native camera P*V (V@0x60, P@0xA0) - the raw 0xE0
                    // matrix from the 64-bit OB56 blob gave zeros -> ESP + aim mode 7 dead since v171ak.
                    float camV[16] = {};
                    vpOk = cameraBase && GetViewProjectionFromCamNat(cameraBase, viewMatrix, camV);
                    if (!vpOk) {
                        ++dVpFail;
                        if (!holdLastVp(600)) { return; }
                        posOk = true;   // holdLastVp restored mainPos as well
                    }
                    if (!posOk) {
                        if (mainTransform) ++dMainTfPos; else ++dMainTfPtr;
                        const float vn = camV[0]*camV[0] + camV[1]*camV[1] + camV[2]*camV[2] +
                                         camV[4]*camV[4] + camV[5]*camV[5] + camV[6]*camV[6] +
                                         camV[8]*camV[8] + camV[9]*camV[9] + camV[10]*camV[10];
                        Vector3 p(-(camV[0]*camV[12] + camV[1]*camV[13] + camV[2]*camV[14]),
                                  -(camV[4]*camV[12] + camV[5]*camV[13] + camV[6]*camV[14]),
                                  -(camV[8]*camV[12] + camV[9]*camV[13] + camV[10]*camV[14]));
                        if (vn > 0.5f && std::isfinite(p.X) && std::isfinite(p.Y) && std::isfinite(p.Z)) {
                            mainPos = p; posOk = true; ++dMainTfFixed;
                        }
                        if (!posOk) { ++dMainTfFail; return; }
                    }
                }
                if (vpOk) { g_lastVP = viewMatrix; g_lastPos = mainPos; g_lastVpAt = vpNow; g_haveVp = true; }
                // v182: camera-state publishing moved to aimsnap::SnapshotThread; keep only the
                // projection scale so the FOV circle == the aim cone.
                // The aim worker projects with  cx = w·(m00,m10,m20) + m30,  cw = w·(m03,m13,m23) + m33,
                // so the horizontal "pixels per tan(angle)" is  (width/2) * |(m00,m10,m20)|  (the
                // norm, not m00 alone: m00 alone shrinks as the camera yaws).
                { float sx = viewMatrix.m00, sy = viewMatrix.m10, sz = viewMatrix.m20;
                  float n = sqrtf(sx*sx + sy*sy + sz*sz);
                  if (n > 0.01f && n < 50.0f) g_aimPxPerTan = 0.5f * (float)width * n; }
                // v76: TickPLL is fed solely by TickSampler (~1 kHz) in aim_worker.impl.h.
                if (!spectating) {   // remote self-check: local player head -> screen
                    static DWORD lastLog = 0;
                    DWORD nowt = GetTickCount();
                    if (nowt - lastLog > 3000) {
                        lastLog = nowt;
                        uintptr_t hn = 0, htv = 0;
                        Vector3 hw;
                        bool hnOk = ReadZStrict(localPlayer + Head, hn) && hn;
                        if (hnOk) ReadZStrict(hn + G32(0x10, 0x08), htv);
                        if (hnOk && htv && GetNodePosition(hn, hw)) {
                            Vector2 sc = WorldToScreen(viewMatrix, hw, width, height);
                            FFLog("self head hn=%llX tv=%llX world=%.1f,%.1f,%.1f screen=%.1f,%.1f (%dx%d) local=%llX", (unsigned long long)hn, (unsigned long long)htv, hw.X, hw.Y, hw.Z, sc.X, sc.Y, width, height, (unsigned long long)localPlayer);
                            WMTrace(htv);
                        } else {
                            FFLog("self head read failed hn=%llX tv=%llX local=%llX", (unsigned long long)hn, (unsigned long long)htv, (unsigned long long)localPlayer);
                        }
                    }
                }

                // Mirror the C# entity cache: rebuild the validated slot list when the guest page
                // walk is clean, and keep drawing the last good list when it is not. Structure
                // reads are strict: a stale page can hand back the previous dictionary's entries
                // array, whose freed slots draw as ghost players. Content reads stay resilient.
                if (currentMatch != espSlotsMatch) { espSlotsMatch = currentMatch; espSlots.clear(); }
                uintptr_t entityDictionary = 0, entities = 0;
                uint32_t entitiesCount = 0;
                bool structOk =
                    ReadZ(currentGame + DictionaryEntities, entityDictionary) && entityDictionary >= 0x10000 &&
                    ReadZStrict(entityDictionary + DictEntriesOff(), entities) && entities >= 0x10000 &&
                    ReadZStrict(entityDictionary + DictCountOff(), entitiesCount) && entitiesCount && entitiesCount <= 4096;
                int diagBadSlots = 0;
                if (structOk) {
                    std::vector<std::pair<uintptr_t, uint32_t>> fresh;
                    fresh.reserve(entitiesCount);
                    int okSlots = 0;
                    for (uint32_t i = 0; i < entitiesCount; ++i) {
                        uintptr_t entry = entities + ArrDataOff() + (uintptr_t)i * DictEntryStride();
                        int32_t hash = 0; uintptr_t ent = 0;
                        if (!ReadZStrict(entry, hash) || !ReadZStrict(entry + DictEntryValOff(), ent)) { ++diagBadSlots; continue; }
                        ++okSlots;
                        if (hash < 0 || ent < 0x10000) continue; // freed slot / junk value
                        fresh.emplace_back(ent, 0u);
                    }
                    // v181: hold the last good slot list when an entry read failed this tick.
                    // A transient strict-read failure used to drop that one entity from the
                    // list -> his ESP box AND his aim candidate blinked together (~1/s). The
                    // hold is bounded to 2 s so a real dictionary change still lands.
                    static DWORD lastCleanSlotSwap = 0;
                    const bool slotHoldExpired = (GetTickCount() - lastCleanSlotSwap) > 2000;
                    if (!fresh.empty() && diagBadSlots * 4 <= okSlots + diagBadSlots &&
                        (diagBadSlots == 0 || espSlots.empty() || slotHoldExpired)) {
                        espSlots.swap(fresh);
                        if (diagBadSlots == 0) lastCleanSlotSwap = GetTickCount();
                    }
                }
                bool espDiag = false;
                {   static DWORD diagT = 0; DWORD nw2 = GetTickCount();
                    if (nw2 - diagT > 2500) { diagT = nw2; espDiag = true;
                        FFLog("ent dict=%llX entries=%llX count=%u slots=%u bad=%d lp=%llX", (unsigned long long)entityDictionary, (unsigned long long)entities, entitiesCount, (unsigned)espSlots.size(), diagBadSlots, (unsigned long long)localPlayer); } }
                int diagN = 0, diagLive = 0, diagSelf = 0, diagNonPlayer = 0, diagTgtDrop = 0, diagNoAvatar = 0, diagAvail = 0, diagMate = 0, diagTeamUnk = 0;

                // v169: self identity must outlive LocalPlayer == 0 (dead / spectating).
                // local player is dead the chain reports LocalPlayer = 0 and the old code reset
                // every self filter (key 0, no head-node / avatar identity): the dead local
                // player stays in the replication dictionary with isTeammate = 0 and was drawn
                // as an enemy for the whole respawn wait. Keep the last known self pointer,
                // dictionary key, head node and avatar model for the life of the match.
                struct SelfId { uintptr_t match = 0, lp = 0, headNode = 0, avMgr = 0, avatar = 0; uint32_t key = 0; };
                static SelfId selfId;
                if (selfId.match != currentMatch) { selfId = SelfId{}; selfId.match = currentMatch; }
                if (!spectating && localPlayer >= 0x10000) {
                    if (selfId.lp != localPlayer) { selfId.lp = localPlayer; selfId.key = 0; }
                    uintptr_t hn = 0, am = 0, av = 0;
                    if (ReadZ(localPlayer + Head, hn) && hn >= 0x10000) selfId.headNode = hn;
                    if (ReadZ(localPlayer + AvatarManager, am) && am >= 0x10000) {
                        selfId.avMgr = am;
                        if (ReadZ(am + Avatar, av) && av >= 0x10000) selfId.avatar = av;
                    }
                }
                const uintptr_t selfHeadNode = selfId.headNode, selfAvatarMgr = selfId.avMgr, selfAvatar = selfId.avatar;
                // v175/v181: aimx::SetSelf + the aim last-good grace moved to aimsnap::SnapshotThread (v182).

                for (size_t si = 0; si < espSlots.size(); ++si) {
                    bool isDead = false, IsKnown = false, IsTeam = false, isVisible = false, hpOk = false;
                    int EspHealthInt = 0, enemyId = (int)si;
                    float DistanceA = 0.0f, rectWidth = 150.0f, rectHeight = 30.0f;

                    struct BonePositions {
                        Vector3 RootV3, HeadV3, NeckV3, HipV3, RightShoulderV3, LeftShoulderV3;
                        Vector3 RightElbowV3, LeftElbowV3, RightWristV3, LeftWristV3, RightFootV3, LeftFootV3;
                    } bonePositions; // Local to for-loop

                    uintptr_t entity = espSlots[si].first; uint32_t key = espSlots[si].second;
                    ++diagLive;
                    if (selfId.lp && entity == selfId.lp) { if (key) selfId.key = key; ++diagSelf; continue; } // never draw our own player (also while spectating)
                    if (selfId.key && key == selfId.key) {
                        ++diagSelf;
                        static DWORD lastSelfKeyLog = 0; DWORD sk = GetTickCount();
                        if (sk - lastSelfKeyLog > 1000) { lastSelfKeyLog = sk; FFLog("self skip ent=%llX key=%u by=dictKey lp=%llX", (unsigned long long)entity, key, (unsigned long long)localPlayer); }
                        continue;
                    }
                    // The dictionary can hold a second wrapper for the local player (respawn/rebind);
                    // match it by its shared head bone or avatar model so it is never drawn or aimed at.
                    {
                        uintptr_t entHeadNode = 0, entMgr = 0, entAv = 0;
                        const char* selfWhy = nullptr;
                        if (selfHeadNode && ReadZ(entity + Head, entHeadNode) && entHeadNode == selfHeadNode) selfWhy = "head";
                        else if (selfAvatarMgr && ReadZ(entity + AvatarManager, entMgr) && entMgr == selfAvatarMgr) selfWhy = "avatarManager";
                        else if (selfAvatar && entMgr && ReadZ(entMgr + Avatar, entAv) && entAv == selfAvatar) selfWhy = "avatar";
                        if (selfWhy) {
                            ++diagSelf;
                            static DWORD lastSelfLog = 0; DWORD st = GetTickCount();
                            if (st - lastSelfLog > 1000) { lastSelfLog = st; FFLog("self skip ent=%llX lp=%llX by=%s", (unsigned long long)entity, (unsigned long long)localPlayer, selfWhy); }
                            continue;
                        }
                    }
                    bool training = false; int known = 0; char clsName[64] = {};
                    uintptr_t avMgr = 0, av = 0, avData = 0; uint8_t visByte = 0, mateByte = 0;
                    const bool visOk = ReadZ(entity + AvatarManager, avMgr) && avMgr &&
                                       ReadZ(avMgr + Avatar, av) && av &&
                                       ReadZ(av + Avatar_IsVisible, visByte);
                    const bool teamOk = av && ReadZ(av + Avatar_Data, avData) && avData &&
                                        ReadZ(avData + Avatar_Data_IsTeam, mateByte);
                    isVisible = visOk && visByte == 1;
                    // v181: restore the v169 per-match IsVisible latch (lost in the v171ak parity
                    // pass). Avatar_IsVisible is a spawn/ready byte: for one enemy it flips
                    // 0<->1 for a tick ~once a second mid-match, and the unlatched gate at
                    // "ShowInvis == false && !isVisible" made his ESP box blink at that cadence.
                    // Once an entity was seen visible this match it stays visible.
                    {
                        static std::unordered_map<uintptr_t, uint8_t> visLatch;
                        static uintptr_t visLatchMatch = 0;
                        if (visLatchMatch != currentMatch) { visLatchMatch = currentMatch; visLatch.clear(); }
                        if (isVisible) { if (visLatch.size() < 4096) visLatch[entity] = 1; }
                        else if (visLatch.count(entity)) isVisible = true;
                    }
                    IsTeam = teamOk && mateByte == 1;
                    if (IsTeam) ++diagMate;
                    if (teamOk && mateByte != 0) continue;   // v172: drop confirmed mates only (fail-open when the team chain is unreadable)
                    uint8_t deadRaw = 0;
                    if (!ReadZ(entity + Player_IsDead, deadRaw)) continue;
                    isDead = (deadRaw != 0);

                    if (ShowFovCircle) { // Global ShowFovCircle
                        ImVec2 fovScreenCenter(g_windowWidth / 2.0f, g_windowHeight / 2.0f); // Local to this if, g_windowWidth/Height are global
                        POINT fovMiddlePos; // Local to this if
                        if (GetBluestacksMiddlePos(fovMiddlePos)) { // Assumes helper defined
                            fovScreenCenter = ImVec2(fovMiddlePos.x - 16, fovMiddlePos.y + 16);
                            // circle radius = pixel radius of the aimbot's cone (AimFovDeg)
                            float conePx = g_aimPxPerTan * tanf(aimx::Get().fovDeg * 0.017453292519943f);
                            if (conePx < 2.0f) conePx = 2.0f;
                            DrawSmoothCircle(fovScreenCenter, conePx, fovThickness); // Assumes DrawSmoothCircle; fovThickness global
                        }
                    }

                   // (removed) AimbotVisible-style head-collider swap. No collider field is
                   // written anywhere in this build: Player+0x54 is left to the game.

                    if (ESPInfo) { // Global ESPInfo
                        // v171f v7a HP chain (probed live 2026-12-24): Player+0x48 -> dataPool,
                        // dataPool+0x08 -> poolObj, poolObj+0x10 -> pool, pool+0x10 -> uint16 HP.
                        // Same shape as Paraxit Data.cs (dataPool+8 -> poolObj+0x10 -> pool,
                        // short at pool+0x10); training dummies read 200.
                        uintptr_t dataPool = 0, poolObj = 0, pool = 0;
                        uint16_t hp = 0;
                        if (ReadZ(entity + Player_Data, dataPool) && dataPool &&
                            ReadZ(dataPool + 0x08, poolObj) && poolObj &&
                            ReadZ(poolObj + 0x10, pool) && pool &&
                            ReadZ(pool + 0x10, hp) && hp) {
                            EspHealthInt = hp;
                            hpOk = true;
                        }
                    }

                    // Bone OFFSET MACROS (Head, Root, Neck, etc.) must be defined.
                    std::vector<std::pair<uintptr_t, Vector3*>> bones_to_read = { // Renamed vector
                        {Head, &bonePositions.HeadV3}, {Root, &bonePositions.RootV3},
                        {Neck, &bonePositions.NeckV3}, {Hip, &bonePositions.HipV3},
                        {RightShoulder, &bonePositions.RightShoulderV3}, {LeftShoulder, &bonePositions.LeftShoulderV3},
                        {RightElbow, &bonePositions.RightElbowV3}, {LeftElbow, &bonePositions.LeftElbowV3},
                        {RightWrist, &bonePositions.RightWristV3}, {LeftWrist, &bonePositions.LeftWristV3},
                        {RightFoot, &bonePositions.RightFootV3}, {LeftFoot, &bonePositions.LeftFootV3}
                    };

                    // Per-bone read success (strict transform walk). A failed bone stays at its
                    // default (0,0,0), which projects to the world origin, so Head and Root must
                    // both have been read and be finite before the entity is used at all.
                    bool boneOk[12] = {};
                    for (size_t bi = 0; bi < bones_to_read.size() && bi < 12; ++bi) {
                        uintptr_t bone_address = 0; // Renamed
                        boneOk[bi] = ReadZStrict(entity + bones_to_read[bi].first, bone_address) && bone_address &&
                                     GetNodePosition(bone_address, *bones_to_read[bi].second);
                    }
                    const Vector3& headV3 = bonePositions.HeadV3;
                    const Vector3& rootV3 = bonePositions.RootV3;
                    const bool headFin = std::isfinite(headV3.X) && std::isfinite(headV3.Y) && std::isfinite(headV3.Z);
                    const bool rootFin = std::isfinite(rootV3.X) && std::isfinite(rootV3.Y) && std::isfinite(rootV3.Z);
                    if (!boneOk[0] || !boneOk[1] || !headFin || !rootFin) {
                        if (espDiag) FFLog("ent skip ent=%llX key=%u bones h=%d r=%d fin=%d/%d", (unsigned long long)entity, key, (int)boneOk[0], (int)boneOk[1], (int)headFin, (int)rootFin);
                        continue;
                    }
                    // v174: a humanoid's head sits ~0.45-2.2 m above the root while standing/crouching,
                    // BUT a knocked (crawling) or prone player lies flat: head ~0.05-0.3 m above the
                    // root and ~1 m sideways (v173 log: 337 pose rejects, 180 of them dy=0.070). The old
                    // dy >= 0.45 gate therefore dropped every knocked enemy (user: "cannot detect
                    // knocked enemies"). Keep only the geometry sanity: the two bones must both be
                    // valid, finite, and within arm's reach of each other.
                    {
                        const bool headInRange = headFin &&
                            std::fabs(headV3.X) < 1e4f && std::fabs(headV3.Y) < 1e4f && std::fabs(headV3.Z) < 1e4f;
                        const bool rootInRange = rootFin &&
                            std::fabs(rootV3.X) < 1e4f && std::fabs(rootV3.Y) < 1e4f && std::fabs(rootV3.Z) < 1e4f;
                        const double dx = (double)headV3.X - (double)rootV3.X;
                        const double dyHeadRoot = (double)headV3.Y - (double)rootV3.Y;
                        const double dz = (double)headV3.Z - (double)rootV3.Z;
                        const double d3 = std::sqrt(dx * dx + dyHeadRoot * dyHeadRoot + dz * dz);
                        const bool magOk = headInRange && rootInRange;
                        const bool poseOk = magOk
                            && dyHeadRoot >= 0.02 && dyHeadRoot <= 2.4
                            && d3 >= 0.15 && d3 <= 2.8;
                        if (!poseOk) {
                            if (espDiag) FFLog("ent skip ent=%llX key=%u head-root dy=%.3f root=(%.2f,%.2f,%.2f) head=(%.2f,%.2f,%.2f) d3=%.3f", (unsigned long long)entity, key, (float)dyHeadRoot, rootV3.X, rootV3.Y, rootV3.Z, headV3.X, headV3.Y, headV3.Z, d3);
                            continue;
                        }
                    }
                    // A failed limb bone collapses to the root instead of drawing to the world origin.
                    for (size_t bi = 2; bi < bones_to_read.size() && bi < 12; ++bi)
                        if (!boneOk[bi]) *bones_to_read[bi].second = rootV3;

                    bool isKnocked = false; // Local to for-loop
                    int xp2 = -1;
                    // v171f v7a knocked (Paraxit Data.cs shape): Player_ShadowBase (0x1DB8) ->
                    // +XPose (0x78) == 8 (EPHYSXPOSE_KNOCKDOWN). Probed live on PlayerNetwork:
                    // shadowBase valid, xpose 0 standing. The old read at Player+0x1A90
                    // (FlightMonoPose) returns 39 on every entity - wrong field, never 8.
                    {
                        uintptr_t shadowBase = 0;
                        if (ReadZ(entity + Player_ShadowBase, shadowBase) && shadowBase &&
                            ReadZ(shadowBase + XPose, xp2) && xp2 == 8) isKnocked = true;
                    }

                    DistanceA = Vector3::Distance(mainPos, bonePositions.HeadV3);
                    if (!std::isfinite(DistanceA) || !(DistanceA > 1.5f)) continue; // v172: restore the 1.5 m floor
                    const float espMax = (maxDistance < 100.f) ? maxDistance : 100.f;
                    const bool nearEsp = (DistanceA <= espMax);
                    // v171am: aim candidates may live out to AimMaxDist (198 m in the ini); only the
                    // ESP draw is clamped to 100 m (ref: clamp(settings+0x64,0,100.0f)).
                    if (!nearEsp && DistanceA > aimx::Get().maxDistM) continue;

                    auto headScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.HeadV3, width, height);
                    auto NeckScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.NeckV3, width, height);
                    // ... (all other ScreenPos calculations for bones) ...
                    auto HipScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.HipV3, width, height);
                    auto RightShoulderScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.RightShoulderV3, width, height);
                    auto RightElbowScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.RightElbowV3, width, height);
                    auto RightWristScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.RightWristV3, width, height);
                    auto LeftShoulderScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.LeftShoulderV3, width, height);
                    auto LeftElbowScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.LeftElbowV3, width, height);
                    auto LeftWristScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.LeftWristV3, width, height);
                    auto RightFootScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.RightFootV3, width, height);
                    auto LeftFootScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.LeftFootV3, width, height);
                    auto bottomScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.RootV3, width, height);
                    auto bottomScreenPosLine = WorldToScreenImVec2(viewMatrix, bonePositions.HeadV3, width, height);

                    // 'x' and 'y' here are from GetWindowRect(hdPlayerWindow, &rect) at the start of THIS new block
                    ImVec2 rectTopLeft = ImVec2(x + headScreenPos.x - rectWidth / 2, y + headScreenPos.y - rectHeight - 10);
                    ImVec2 rectBottomRight = ImVec2(x + headScreenPos.x + rectWidth / 2, y + headScreenPos.y - 10);

                    Vector2 PlayerPosHead(x + headScreenPos.x, y + headScreenPos.y); // Assumes Vector2
                    Vector2 PlayerPosBott(x + bottomScreenPos.x, y + bottomScreenPos.y); // Assumes Vector2
                    float CornerHeight = std::abs(PlayerPosHead.Y - PlayerPosBott.Y);
                    float CornerWidth = CornerHeight * 0.65f;

                    // v182: the aim candidate push moved to aimsnap::SnapshotThread (reference
                    // parity: head bone 0x4DC only, no pose / 1.5 m / range / cap pruning, ~2 ms
                    // frame refresh instead of once per render frame).
                    if (!nearEsp) continue; // v171am: ESP box only up to the 100 m draw range
                    if (ShowInvis == false && !isVisible) continue; // Global ShowInvis

                    // v193: no FindWindow here - BlueStacks 5 titles every instance "<name> N"
                    // ("BlueStacks App Player 3"), so the exact-title lookup returned NULL and every
                    // entity was skipped ("ent no emulator window"). The host render window
                    // (hdPlayerWindow = child "HD-Player" of the BlueStacks window) rect
                    // (x,y,width,height) IS the emulator client area on screen.
                    int emulatorWidth = width;
                    int emulatorHeight = height;
                    int clientX = x;
                    int clientY = y;

                    // This 'isOnScreen' is local to the for-loop, checks if head is within emulator client area
                    bool esp_is_on_screen = (headScreenPos.x > 0 && headScreenPos.y > 0 &&
                        (x + headScreenPos.x) >= clientX && (x + headScreenPos.x) <= clientX + emulatorWidth &&
                        (y + headScreenPos.y) >= clientY && (y + headScreenPos.y) <= clientY + emulatorHeight);

                    if (espDiag && diagN < 10) { ++diagN;
                        uintptr_t hbAddr = 0; bool hbOk = ReadZ(entity + Head, hbAddr);
                        uint8_t rec18 = 0, needUpd = 0; uintptr_t infoPtr = 0, shadowB = 0, selfKlass = 0;
                        ReadZ(entity + 0x28, rec18); ReadZ(entity + 0x30, infoPtr); ReadZ(entity + 0x20, needUpd);
                        ReadZ(entity + Player_ShadowBase, shadowB); ReadZ(entity, selfKlass);
                        char kcls[64] = {};
                        if (selfKlass) ClassNameCached(selfKlass, kcls, sizeof(kcls));
                        FFLog("ent pos ent=%llX key=%u cls=%s kcls=%s tra=%d known=%d rec=%u info=%llX nu=%u sh=%llX headNode=%llX ok=%d hw=%.1f,%.1f,%.1f dist=%.1f scr=%.1f,%.1f on=%d",
                            (unsigned long long)entity, key, clsName, kcls, training ? 1 : 0, known, rec18, (unsigned long long)infoPtr, needUpd, (unsigned long long)shadowB, (unsigned long long)hbAddr, (int)hbOk,
                            bonePositions.HeadV3.X, bonePositions.HeadV3.Y, bonePositions.HeadV3.Z,
                            DistanceA, headScreenPos.x, headScreenPos.y, (int)esp_is_on_screen); }
                    // (v171am: the aim candidate push now happens before the ESP visibility gate)
                    if (isDead) continue;                    // dead / pooled replication entries are not drawn (box under the floor)
                    
                    if (!esp_is_on_screen) continue; // Renamed for clarity

                    auto vList = ImGui::GetBackgroundDrawList();
                    vList->PushClipRect(ImVec2((float)clientX, (float)clientY), ImVec2((float)clientX + emulatorWidth, (float)clientY + emulatorHeight), true);

                    // This 'screenCenter' is local to the for-loop, for ESP drawing. Uses g_windowWidth/Height (overlay window).
                    ImVec2 esp_screen_center(g_windowWidth / 2.0f, g_windowHeight / 2.0f); // Renamed
                    // POINT esp_middle_pos; // Not used in the provided snippet for this 'screenCenter'

                    // Globals: ESPBoxV1, RgbMode, rgbSpeed, boxColornormalv1, etc.
                    // Custom functions: getCurrentTime, AddShadowRect, AddShadowLineH/V, ImBezierCubicCalc, ReadStringZ2, FindFontForChar
                    // M_PI and std::clamp require <cmath> and <algorithm>
                    // Global color vars: healthcolor, boxColor (if used by ESPBoxV1/V2), lineColorEnemy, bonesColor, boxColorFilled, distanciaColor, nameColor
                    // Global font vars like font::second_font

                    if (ESPBoxV1 && !IsTeam) {
                        // ... (Full ESPBoxV1 drawing logic from your new block) ...
                        // Ensure 'boxColor' variable is defined if used, or replace with boxColornormalv1 directly
                        float XBox = PlayerPosHead.X - (CornerWidth / 2);
                        float YBox = PlayerPosHead.Y - 10.0f;
                        // ... (rest of ESPBoxV1)
                        ImU32 boxColorToUse_v1;
                        if (RgbMode) { /* ... RGB logic ... */ boxColorToUse_v1 = IM_COL32_WHITE; /*placeholder*/ }
                        else { boxColorToUse_v1 = isKnocked ? IM_COL32(255, 0, 0, 255) : ImGui::GetColorU32(boxColornormalv1); }
                        vList->AddRect(ImVec2(XBox, YBox), ImVec2(XBox + CornerWidth, YBox + CornerHeight + 20.0f), boxColorToUse_v1, 0.0f, ImDrawFlags_None, 1.5f);

                    }
                    if (ESPBoxV2 && !IsTeam) {
                        float XBox = PlayerPosHead.X - (CornerWidth / 2);
                        float YBox = PlayerPosHead.Y - 10.0f;
                        float WBox = CornerWidth;
                        float HBox = CornerHeight + 20.0f;

                        float lineLengthH = WBox * 0.30f;
                        float lineLengthV = HBox * 0.35f;
                        float thickness = 2.0f;

                        float shadowPad = 2.0f;
                        float shadowThickness = 10.0f;
                        ImVec2 shadowOffset = ImVec2(1.5f, 1.5f);

                        ImU32 boxColorx = ImGui::ColorConvertFloat4ToU32(boxColornormalv2);

                        if (RgbMode) {
                            double time = getCurrentTime();
                            float frequency = rgbSpeed;
                            float red = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * time));
                            float green = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * time + 2.0 * M_PI / 3.0));
                            float blue = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * time + 4.0 * M_PI / 3.0));
                            boxColorx = ImGui::ColorConvertFloat4ToU32(ImVec4(red, green, blue, 1.0f));
                            boxColor = ImVec4(red, green, blue, 1.0f);
                        }
                        else {
                            boxColorx = isKnocked ? ImGui::GetColorU32(IM_COL32(255, 0, 0, 255)) : ImGui::GetColorU32(boxColornormalv2);
                        }

                        auto AddShadowLineH = [&](float x, float y, float len) {
                            float shadowYMin = y - (shadowPad + thickness) / 2.0f;
                            float shadowYMax = y + (shadowPad + thickness) / 2.0f;
                            vList->AddShadowRect(
                                ImVec2(x - shadowPad / 2.0f, shadowYMin),
                                ImVec2(x + len + shadowPad / 2.0f, shadowYMax),
                                boxColorx, shadowThickness, shadowOffset, 0, 5.0f);
                            vList->AddLine(ImVec2(x, y), ImVec2(x + len, y), boxColorx, thickness);
                            };

                        auto AddShadowLineV = [&](float x, float y, float len) {
                            float shadowXMin = x - (shadowPad + thickness) / 2.0f;
                            float shadowXMax = x + (shadowPad + thickness) / 2.0f;
                            vList->AddShadowRect(
                                ImVec2(shadowXMin, y - shadowPad / 2.0f),
                                ImVec2(shadowXMax, y + len + shadowPad / 2.0f),
                                boxColorx, shadowThickness, shadowOffset, 0, 5.0f);
                            vList->AddLine(ImVec2(x, y), ImVec2(x, y + len), boxColorx, thickness);
                            };

                        AddShadowLineH(XBox, YBox, lineLengthH);
                        AddShadowLineV(XBox, YBox, lineLengthV);

                        AddShadowLineH(XBox + WBox - lineLengthH, YBox, lineLengthH);
                        AddShadowLineV(XBox + WBox, YBox, lineLengthV);

                        AddShadowLineV(XBox, YBox + HBox - lineLengthV, lineLengthV);
                        AddShadowLineH(XBox, YBox + HBox, lineLengthH);

                        AddShadowLineV(XBox + WBox, YBox + HBox - lineLengthV, lineLengthV);
                        AddShadowLineH(XBox + WBox - lineLengthH, YBox + HBox, lineLengthH);
                    }
                    if (ESPLine && !IsTeam) {
                        ImVec2 startPoint;
                        switch (lineType) {
                        case 0: startPoint = ImVec2(clientX + (emulatorWidth / 2), clientY + 33); break;
                        case 1: startPoint = ImVec2(clientX + (emulatorWidth / 2), clientY + (emulatorHeight / 2)); break;
                        case 2: startPoint = ImVec2(clientX + (emulatorWidth / 2), clientY + (emulatorHeight - 20)); break;
                        default: startPoint = ImVec2(clientX + (emulatorWidth / 2), clientY + 33); break;
                        }

                        ImVec2 endPoint = ImVec2(x + bottomScreenPosLine.x, y + bottomScreenPosLine.y);

                        ImU32 lineColor;
                        if (RgbMode) {
                            double time = getCurrentTime();
                            float frequency = rgbSpeed;
                            float red = 0.5f * (1.0f + sin(2.0 * M_PI * frequency * time));
                            float green = 0.5f * (1.0f + sin(2.0 * M_PI * frequency * time + 2.0 * M_PI / 3.0));
                            float blue = 0.5f * (1.0f + sin(2.0 * M_PI * frequency * time + 4.0 * M_PI / 3.0));
                            lineColor = ImGui::ColorConvertFloat4ToU32(ImVec4(red, green, blue, 1.0f));
                        }
                        else {
                            lineColor = isKnocked ? ImGui::GetColorU32(IM_COL32(255, 0, 0, 255)) : ImGui::GetColorU32(lineColorEnemy);
                        }


                        if (lineType1 == 0) {
                            ImVec2 enemyPos = ImVec2(x + headScreenPos.x, y + headScreenPos.y);
                            for (float thickness = EsplineWidth + 2.0f; thickness > EsplineWidth; thickness -= 1.5f) {
                                vList->AddLine(startPoint, enemyPos,
                                    ImColor(ImGui::ColorConvertU32ToFloat4(lineColor).x,
                                        ImGui::ColorConvertU32ToFloat4(lineColor).y,
                                        ImGui::ColorConvertU32ToFloat4(lineColor).z, 0.0f),
                                    thickness);
                            }
                            vList->AddLine(startPoint, enemyPos, lineColor, EsplineWidth);
                        }

                        else if (lineType1 == 1) {

                            ImVec2 control1 = ImVec2(startPoint.x, (startPoint.y + endPoint.y) / 2 - 50);
                            ImVec2 control2 = ImVec2(endPoint.x, (startPoint.y + endPoint.y) / 2 + 50);
                            const int segments = 50;
                            double time = getCurrentTime();
                            float frequency = rgbSpeed;

                            for (int i = 0; i < segments; i++) {
                                float t1 = float(i) / segments;
                                float t2 = float(i + 1) / segments;
                                ImVec2 p1 = ImBezierCubicCalc(startPoint, control1, control2, endPoint, t1);
                                ImVec2 p2 = ImBezierCubicCalc(startPoint, control1, control2, endPoint, t2);

                                float red = 0.5f * (1.0f + sin(2.0 * M_PI * frequency * (time + t1)));
                                float green = 0.5f * (1.0f + sin(2.0 * M_PI * frequency * (time + t1) + 2.0 * M_PI / 3.0));
                                float blue = 0.5f * (1.0f + sin(2.0 * M_PI * frequency * (time + t1) + 4.0 * M_PI / 3.0));

                                ImU32 color = ImGui::ColorConvertFloat4ToU32(ImVec4(red, green, blue, 1.0f));
                                vList->AddLine(p1, p2, color, EsplineWidth);
                            }
                        }

                        else if (lineType1 == 2) {
                            ImVec2 enemyPos = ImVec2(x + headScreenPos.x, y + headScreenPos.y);

                            const int segments = 15;
                            float amplitude = 15.0f;

                            for (int j = 0; j < segments; j++) {
                                float t1 = float(j) / segments;
                                float t2 = float(j + 1) / segments;

                                ImVec2 p1(startPoint.x + t1 * (enemyPos.x - startPoint.x),
                                    startPoint.y + t1 * (enemyPos.y - startPoint.y) + ((j % 2 == 0) ? amplitude : -amplitude));
                                ImVec2 p2(startPoint.x + t2 * (enemyPos.x - startPoint.x),
                                    startPoint.y + t2 * (enemyPos.y - startPoint.y) + ((j % 2 == 0) ? -amplitude : amplitude));

                                ImU32 lineColor = RgbMode ?
                                    ImGui::ColorConvertFloat4ToU32(ImVec4(
                                        0.5f * (1.0f + std::sin(2.0 * 3.14159265 * 0.5f * getCurrentTime())),
                                        0.5f * (1.0f + std::sin(2.0 * 3.14159265 * 0.5f * getCurrentTime() + 2.0 * 3.14159265 / 3.0)),
                                        0.5f * (1.0f + std::sin(2.0 * 3.14159265 * 0.5f * getCurrentTime() + 4.0 * 3.14159265 / 3.0)),
                                        1.0f)) :
                                    (isKnocked ? IM_COL32(255, 0, 0, 255) : ImGui::GetColorU32(lineColorEnemy));

                                for (float thickness = EsplineWidth + 2.0f; thickness > EsplineWidth; thickness -= 1.5f) {
                                    vList->AddLine(p1, p2,
                                        ImColor(ImGui::ColorConvertU32ToFloat4(lineColor).x,
                                            ImGui::ColorConvertU32ToFloat4(lineColor).y,
                                            ImGui::ColorConvertU32ToFloat4(lineColor).z, 0.0f),
                                        thickness);
                                }

                                vList->AddLine(p1, p2, lineColor, EsplineWidth);
                            }
                        }
                    }
                    if (ESPBones && !IsTeam) {
                        ImU32 boneColor;

                        if (isKnocked) {
                            boneColor = IM_COL32(255, 0, 0, 255);
                        }
                        else if (RgbMode) {
                            auto getRGBColor = [&](float offset) -> ImU32 {
                                double time = getCurrentTime();
                                float frequency = rgbSpeed;
                                float red = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * (time + offset)));
                                float green = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * (time + offset) + 2.0 * M_PI / 3.0));
                                float blue = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * (time + offset) + 4.0 * M_PI / 3.0));
                                return IM_COL32(red * 255, green * 255, blue * 255, 255);
                                };

                            if (headScreenPos.x > 0 && NeckScreenPos.x > 0 && HipScreenPos.x > 0 && DistanceA > 1.0f) {
                                float baseCircleSize = 2.f;
                                float distanceFactor = std::clamp(100.0f / DistanceA, 0.5f, 1.5f);
                                float circleSize = baseCircleSize * distanceFactor;

                                const float boneThickness = 2.5f;
                                vList->AddCircle(ImVec2(x + headScreenPos.x, y + headScreenPos.y), circleSize, getRGBColor(0.1f), 0, boneThickness);
                                vList->AddLine(ImVec2(x + headScreenPos.x, y + headScreenPos.y), ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), getRGBColor(0.2f), boneThickness);
                                vList->AddLine(ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), ImVec2(x + HipScreenPos.x, y + HipScreenPos.y), getRGBColor(0.3f), boneThickness);
                                vList->AddLine(ImVec2(x + HipScreenPos.x, y + HipScreenPos.y), ImVec2(x + RightFootScreenPos.x, y + RightFootScreenPos.y), getRGBColor(0.4f), boneThickness);
                                vList->AddLine(ImVec2(x + HipScreenPos.x, y + HipScreenPos.y), ImVec2(x + LeftFootScreenPos.x, y + LeftFootScreenPos.y), getRGBColor(0.5f), boneThickness);
                                vList->AddLine(ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), ImVec2(x + RightShoulderScreenPos.x, y + RightShoulderScreenPos.y), getRGBColor(0.6f), boneThickness);
                                vList->AddLine(ImVec2(x + RightShoulderScreenPos.x, y + RightShoulderScreenPos.y), ImVec2(x + RightElbowScreenPos.x, y + RightElbowScreenPos.y), getRGBColor(0.7f), boneThickness);
                                vList->AddLine(ImVec2(x + RightElbowScreenPos.x, y + RightElbowScreenPos.y), ImVec2(x + RightWristScreenPos.x, y + RightWristScreenPos.y), getRGBColor(0.8f), boneThickness);
                                vList->AddLine(ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), ImVec2(x + LeftShoulderScreenPos.x, y + LeftShoulderScreenPos.y), getRGBColor(0.9f), boneThickness);
                                vList->AddLine(ImVec2(x + LeftShoulderScreenPos.x, y + LeftShoulderScreenPos.y), ImVec2(x + LeftElbowScreenPos.x, y + LeftElbowScreenPos.y), getRGBColor(1.0f), boneThickness);
                                vList->AddLine(ImVec2(x + LeftElbowScreenPos.x, y + LeftElbowScreenPos.y), ImVec2(x + LeftWristScreenPos.x, y + LeftWristScreenPos.y), getRGBColor(1.1f), boneThickness);
                            }
                        }
                        else {
                            boneColor = ImGui::GetColorU32(bonesColor);
                            if (headScreenPos.x > 0 && NeckScreenPos.x > 0 && HipScreenPos.x > 0 && DistanceA > 1.0f) {
                                float baseCircleSize = 2.f;
                                float distanceFactor = std::clamp(100.0f / DistanceA, 0.5f, 1.5f);
                                float circleSize = baseCircleSize * distanceFactor;

                                const float boneThickness = 2.5f;
                                vList->AddCircle(ImVec2(x + headScreenPos.x, y + headScreenPos.y), circleSize, boneColor, 0, boneThickness);
                                vList->AddLine(ImVec2(x + headScreenPos.x, y + headScreenPos.y), ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), ImVec2(x + HipScreenPos.x, y + HipScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + HipScreenPos.x, y + HipScreenPos.y), ImVec2(x + RightFootScreenPos.x, y + RightFootScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + HipScreenPos.x, y + HipScreenPos.y), ImVec2(x + LeftFootScreenPos.x, y + LeftFootScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), ImVec2(x + RightShoulderScreenPos.x, y + RightShoulderScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + RightShoulderScreenPos.x, y + RightShoulderScreenPos.y), ImVec2(x + RightElbowScreenPos.x, y + RightElbowScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + RightElbowScreenPos.x, y + RightElbowScreenPos.y), ImVec2(x + RightWristScreenPos.x, y + RightWristScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), ImVec2(x + LeftShoulderScreenPos.x, y + LeftShoulderScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + LeftShoulderScreenPos.x, y + LeftShoulderScreenPos.y), ImVec2(x + LeftElbowScreenPos.x, y + LeftElbowScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + LeftElbowScreenPos.x, y + LeftElbowScreenPos.y), ImVec2(x + LeftWristScreenPos.x, y + LeftWristScreenPos.y), boneColor, boneThickness);
                            }
                        }
                    }
                    if (ESPBoxFILLED && !IsTeam) {
                        float XBox = PlayerPosHead.X - (CornerWidth / 2);
                        float YBox = PlayerPosHead.Y - 10.0f;
                        float WBox = CornerWidth;
                        float HBox = CornerHeight + 20.0f;
                        float rounding = 0.0f;

                        if (RgbMode) {
                            double time = getCurrentTime();
                            float frequency = rgbSpeed;
                            auto getRGBColor = [&](float offset, int alpha) -> ImU32 {
                                float red = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset)));
                                float green = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset) + 2.0 * 3.14159265 / 3.0));
                                float blue = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset) + 4.0 * 3.14159265 / 3.0));
                                return IM_COL32(red * 255, green * 255, blue * 255, alpha);
                                };

                            vList->AddRectFilled(ImVec2(XBox, YBox), ImVec2(XBox + WBox, YBox + HBox), getRGBColor(0.2f, 80), rounding, ImDrawFlags_RoundCornersNone);
                        }
                        else {
                            ImVec4 currentColor = isVisible ? boxColorFilled : boxColorFilled;
                            ImU32 boxFillColor = IM_COL32(currentColor.x * 255, currentColor.y * 255, currentColor.z * 255, 50);
                            vList->AddRectFilled(ImVec2(XBox, YBox), ImVec2(XBox + WBox, YBox + HBox), boxFillColor, rounding, ImDrawFlags_RoundCornersNone);
                        }
                    }
                    if (ESPInfo && !IsTeam) {
                        std::string strEspNameScan = "[BOT]";

                        uintptr_t nameAddr = 0;
                        if (ReadZ(entity + Player_Name, nameAddr) && nameAddr) {
                            int nameLen = 0;
                            if (ReadZ(nameAddr + StrLenOff(), nameLen) && nameLen > 0 && nameLen < 256) {
                                std::string nm = ReadStringZ2(nameAddr + StrCharsOff(), nameLen);
                                if (!nm.empty()) strEspNameScan = nm; // keep [BOT] when the read fails
                            }
                        }

                        ImVec2 nameTextSize(0.0f, 0.0f);
                        float nameFontHeight = 0.0f;

                        for (size_t i = 0; i < strEspNameScan.size(); ) {
                            unsigned int c = 0;
                            int char_len = ImTextCharFromUtf8(&c, strEspNameScan.c_str() + i, strEspNameScan.c_str() + strEspNameScan.size());
                            if (char_len == 0) break;

                            ImFont* font = FindFontForChar(c);

                            char utf8_char[5] = {};
                            memcpy(utf8_char, strEspNameScan.c_str() + i, char_len);
                            ImVec2 charSize = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, utf8_char);

                            nameTextSize.x += charSize.x;
                            nameFontHeight = ImMax(nameFontHeight, charSize.y);

                            i += char_len;
                        }
                        nameTextSize.y = nameFontHeight;

                        std::string distStr = std::to_string(static_cast<int>(DistanceA)) + "m";
                        ImVec2 distTextSize(0.0f, 0.0f);
                        float distFontHeight = 0.0f;

                        for (size_t i = 0; i < distStr.size(); ) {
                            unsigned int c = 0;
                            int char_len = ImTextCharFromUtf8(&c, distStr.c_str() + i, distStr.c_str() + distStr.size());
                            if (char_len == 0) break;

                            ImFont* font = FindFontForChar(c);

                            char utf8_char[5] = {};
                            memcpy(utf8_char, distStr.c_str() + i, char_len);
                            ImVec2 charSize = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, utf8_char);

                            distTextSize.x += charSize.x;
                            distFontHeight = ImMax(distFontHeight, charSize.y);

                            i += char_len;
                        }
                        distTextSize.y = distFontHeight;

                        float circleDiameter = 10.0f * 2;
                        float paddingLeft = 10.0f;
                        float paddingRight = 25.0f;
                        float distanceRightMargin = 5.0f;
                        float barHeight = 3.0f;
                        float bgHeight = 18.0f;

                        float barWidth = circleDiameter + paddingLeft + nameTextSize.x + paddingRight + distTextSize.x + distanceRightMargin;

                        float barX = PlayerPosHead.X - (barWidth / 2.0f);
                        float barY = PlayerPosHead.Y - bgHeight - 4.0f;

                        float healthPercentage = 1.0f; // ref: unreadable/out-of-range -> 1.0
                        if (hpOk && EspHealthInt >= 0 && EspHealthInt < 1000)
                            healthPercentage = (EspHealthInt < 231) ? (EspHealthInt / 200.0f) : (EspHealthInt / 500.0f);
                        float filledWidth = barWidth * healthPercentage;

                        ImVec4 colorSalud = ImLerp(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), ImVec4(healthcolor), healthPercentage);
                        ImU32 colorSaludU32 = ImGui::ColorConvertFloat4ToU32(colorSalud);

                        vList->AddRectFilled(ImVec2(barX, barY), ImVec2(barX + barWidth, barY + bgHeight), IM_COL32(0, 0, 0, 192), 2.0f);

                        vList->AddShadowRect(ImVec2(barX, barY), ImVec2(barX + filledWidth, barY + barHeight), colorSaludU32, 20.f, ImVec2(0, 0), 0, 5.f);
                        vList->AddRectFilled(ImVec2(barX, barY), ImVec2(barX + filledWidth, barY + barHeight), colorSaludU32, 2.0f);

                        ImVec2 circleCenter = ImVec2(barX + 9, barY + bgHeight / 2.0f + 1.5f);
                        vList->AddCircleFilled(circleCenter, (bgHeight - barHeight) / 2.0f - 2.0f, colorSaludU32);
                        vList->AddShadowCircle(circleCenter, (bgHeight - barHeight) / 2.0f - 2.0f, colorSaludU32, 30.f, ImVec2(0, 0), 0, 20);

                        float textX = barX + circleDiameter + paddingLeft;
                        float textY = barY + (bgHeight - nameTextSize.y) / 2.0f + 3.0f;
                        ImVec2 cursor(textX, textY - 2.0f);

                        for (size_t i = 0; i < strEspNameScan.size(); ) {
                            unsigned int c = 0;
                            int char_len = ImTextCharFromUtf8(&c, strEspNameScan.c_str() + i, strEspNameScan.c_str() + strEspNameScan.size());
                            if (char_len == 0) break;

                            ImFont* font = FindFontForChar(c);
                            ImGui::PushFont(font);

                            char utf8_char[5] = {};
                            memcpy(utf8_char, strEspNameScan.c_str() + i, char_len);

                            ImVec2 charSize = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, utf8_char);
                            vList->AddText(cursor, ImGui::GetColorU32(nameColor), utf8_char);
                            cursor.x += charSize.x;

                            ImGui::PopFont();
                            i += char_len;
                        }

                        ImVec2 distancePosition(barX + barWidth - distTextSize.x - distanceRightMargin, barY + 3.0f);

                        if (RgbMode) {
                            double time = getCurrentTime();
                            float frequency = rgbSpeed;
                            auto getRGBColor = [&](float offset, int alpha) -> ImU32 {
                                float red = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset)));
                                float green = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset) + 2.0 * 3.14159265 / 3.0));
                                float blue = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset) + 4.0 * 3.14159265 / 3.0));
                                return IM_COL32(static_cast<int>(red * 255), static_cast<int>(green * 255), static_cast<int>(blue * 255), alpha);
                                };

                            ImGui::PushFont(font::second_font);
                            vList->AddText(distancePosition, getRGBColor(0.3f, 255), distStr.c_str());
                            ImGui::PopFont();
                        }
                        else {
                            ImGui::PushFont(font::second_font);
                            vList->AddText(distancePosition, ImGui::GetColorU32(distanciaColor), distStr.c_str());
                            ImGui::PopFont();
                        }

                        // v171r: the "HP 100" number under the bar was removed on request;
                        // only the KNOCKED tag stays.
                        if (isKnocked) {
                            ImGui::PushFont(font::second_font);
                            const char* st = "KNOCKED";
                            ImVec2 stSz = ImGui::CalcTextSize(st);
                            vList->AddText(ImVec2(PlayerPosHead.X - stSz.x * 0.5f, barY - stSz.y - 1.0f), IM_COL32(255, 70, 70, 255), st);
                            ImGui::PopFont();
                        }
                    }

                    vList->PopClipRect();
                } // END of for loop through entities
                if (espDiag) FFLog("ent stats count=%u slots=%u bad=%d live=%d self=%d nonplayer=%d tdrop=%d noav=%d av=%d mate=%d teamunk=%d", entitiesCount, (unsigned)espSlots.size(), diagBadSlots, diagLive, diagSelf, diagNonPlayer, diagTgtDrop, diagNoAvatar, diagAvail, diagMate, diagTeamUnk);
                // ===== END OF YOUR NEW CODE BLOCK =====
            })();
