// ============================================================================
// Nyx Panel — Offline 420x584 WebView2 Loader Logic (Exact Preview Parity)
// Zero network, zero Discord RPC, zero screen capture, zero webhooks.
// ============================================================================
(function () {
  "use strict";

  const STEPS = [
    { label: "OPEN YOUR EMULATOR", pct: 16 },
    { label: "INJECTING CODES...", pct: 34 },
    { label: "CONNECTED TO ADB", pct: 52 },
    { label: "CHECKING FREE FIRE STATUS...", pct: 70 },
    { label: "FREE FIRE STARTED", pct: 86 },
    { label: "PROCESS COMPLETED SUCCESSFULLY", pct: 100 },
  ];

  function postToHost(payload) {
    try {
      if (window.chrome && window.chrome.webview && window.chrome.webview.postMessage) {
        window.chrome.webview.postMessage(payload);
      }
    } catch { /* ignore outside WebView2 */ }
  }

  let toastTimer = null;
  function showToast(msg) {
    const t = document.getElementById("miniToast");
    if (!t) return;
    t.textContent = msg;
    t.hidden = false;
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => { t.hidden = true; }, 2200);
  }

  function showScreen(id) {
    document.querySelectorAll(".screen").forEach((s) => s.classList.toggle("active", s.id === id));
  }

  // Lerp cursor spotlight
  const shell = document.getElementById("loaderShell");
  const spot = { tx: 210, ty: 292, cx: 210, cy: 292 };
  shell.addEventListener("pointermove", (e) => {
    const r = shell.getBoundingClientRect();
    spot.tx = e.clientX - r.left;
    spot.ty = e.clientY - r.top;
  });

  // Glowing crimson ember particles
  const canvas = document.getElementById("emberCanvas");
  const ctx = canvas.getContext("2d");
  canvas.width = 420;
  canvas.height = 584;
  const dots = Array.from({ length: 34 }, () => ({
    x: Math.random() * 420,
    y: Math.random() * 584,
    r: 0.9 + Math.random() * 1.9,
    vx: (Math.random() - 0.5) * 0.25,
    vy: -0.18 - Math.random() * 0.34,
    a: 0.22 + Math.random() * 0.44,
    hot: Math.random() > 0.7,
  }));

  function frame() {
    spot.cx += (spot.tx - spot.cx) * 0.14;
    spot.cy += (spot.ty - spot.cy) * 0.14;
    shell.style.setProperty("--px", `${spot.cx.toFixed(1)}px`);
    shell.style.setProperty("--py", `${spot.cy.toFixed(1)}px`);

    ctx.clearRect(0, 0, 420, 584);
    for (const d of dots) {
      d.x += d.vx;
      d.y += d.vy;
      if (d.y < -8) { d.y = 592; d.x = Math.random() * 420; }
      if (d.x < -8) d.x = 428;
      if (d.x > 428) d.x = -8;
      ctx.beginPath();
      ctx.arc(d.x, d.y, d.r, 0, Math.PI * 2);
      ctx.fillStyle = d.hot ? `rgba(255,220,226,${d.a})` : `rgba(239,35,60,${d.a})`;
      ctx.shadowColor = "rgba(239,35,60,0.7)";
      ctx.shadowBlur = d.hot ? 10 : 6;
      ctx.fill();
    }
    ctx.shadowBlur = 0;
    requestAnimationFrame(frame);
  }
  requestAnimationFrame(frame);

  // Segmented Sign in / Create account switch
  let authMode = "login";
  const segThumb = document.getElementById("authSegThumb");
  const licenseWrap = document.getElementById("licenseWrap");
  const metaRow = document.getElementById("metaRow");
  const authTitle = document.getElementById("authTitle");
  const authSub = document.getElementById("authSubtitle");
  const btnText = document.getElementById("loginBtnText");
  const err = document.getElementById("errorBanner");

  document.querySelectorAll("[data-auth-mode]").forEach((btn) => {
    btn.addEventListener("click", () => {
      authMode = btn.dataset.authMode;
      const isReg = authMode === "register";
      document.querySelectorAll("[data-auth-mode]").forEach((b) => b.classList.toggle("active", b === btn));
      segThumb.style.transform = isReg ? "translateX(100%)" : "translateX(0%)";
      licenseWrap.classList.toggle("open", isReg);
      metaRow.style.display = isReg ? "none" : "flex";
      err.hidden = true;
      authTitle.textContent = isReg ? "Create account" : "Welcome back";
      authSub.innerHTML = isReg
        ? 'Register with your <span class="nyx-glow">Nyx</span> license key'
        : 'Sign in to continue to <span class="nyx-glow">Nyx Panel</span>';
      btnText.textContent = isReg ? "Create account" : "Sign in";
    });
  });

  // Animated typing FX (charPop + smooth glowing caret + icon bump)
  function attachTypingFX(input) {
    if (!input) return;
    const parent = input.parentElement;
    const wrap = document.createElement("div");
    wrap.className = "typing-wrap";
    parent.insertBefore(wrap, input);
    wrap.appendChild(input);

    const mirror = document.createElement("div");
    mirror.className = "typing-mirror";
    wrap.appendChild(mirror);

    const caret = document.createElement("span");
    caret.className = "typing-caret";
    wrap.appendChild(caret);

    let prev = "";
    function sync(popLast) {
      const focused = document.activeElement === input;
      const sel = input.selectionStart !== input.selectionEnd;
      wrap.classList.toggle("is-focused", focused);
      const disp = input.type === "password" ? "•".repeat((input.value || "").length) : (input.value || "");
      const fx = focused && !sel && disp.length > 0;
      wrap.classList.toggle("fx-active", fx);
      mirror.style.display = fx ? "flex" : "none";
      mirror.style.paddingLeft = getComputedStyle(input).paddingLeft;
      if (!fx) { prev = disp; return; }

      const idx = typeof input.selectionStart === "number" ? input.selectionStart : disp.length;
      const changed = popLast || disp !== prev || !mirror.childElementCount;
      let anchor = null;
      if (changed) {
        mirror.innerHTML = "";
        for (let i = 0; i < disp.length; i++) {
          const sp = document.createElement("span");
          sp.className = "typing-char" + (popLast && disp.length > prev.length && i === idx - 1 ? " pop" : "");
          sp.textContent = disp[i];
          mirror.appendChild(sp);
          if (i === idx - 1) anchor = sp;
        }
      } else {
        anchor = idx > 0 ? mirror.children[idx - 1] : null;
      }
      const pad = parseFloat(getComputedStyle(input).paddingLeft) || 0;
      caret.style.transform = `translate(${anchor ? anchor.offsetLeft + anchor.offsetWidth : pad}px, -50%)`;
      prev = disp;
    }

    function bumpIcon() {
      const ic = parent.querySelector(".field-ic");
      if (!ic) return;
      ic.classList.remove("keystroke-bump");
      void ic.offsetWidth;
      ic.classList.add("keystroke-bump");
    }

    input.addEventListener("focus", () => sync(false));
    input.addEventListener("blur", () => { wrap.classList.remove("is-focused", "fx-active"); mirror.style.display = "none"; });
    input.addEventListener("input", () => { sync(true); bumpIcon(); });
    input.addEventListener("keyup", () => sync(false));
    input.addEventListener("click", () => sync(false));
    input.addEventListener("select", () => sync(false));
  }

  attachTypingFX(document.getElementById("username"));
  attachTypingFX(document.getElementById("password"));
  attachTypingFX(document.getElementById("licenseKey"));

  document.getElementById("togglePwBtn").addEventListener("click", () => {
    const pw = document.getElementById("password");
    pw.type = pw.type === "password" ? "text" : "password";
    pw.dispatchEvent(new Event("keyup"));
  });

  document.getElementById("forgotPwBtn").addEventListener("click", () => showToast("Contact support via your community invite."));
  document.getElementById("discordBtn").addEventListener("click", () => showToast("Community invite (offline preview)."));

  // Local Login -> 6-step Splash -> Hooked
  const form = document.getElementById("loginForm");
  const btn = document.getElementById("loginBtn");
  const spin = document.getElementById("loginSpinner");

  form.addEventListener("submit", (e) => {
    e.preventDefault();
    const u = document.getElementById("username").value.trim();
    const p = document.getElementById("password").value.trim();
    const lic = document.getElementById("licenseKey").value.trim();
    if (!u || !p || (authMode === "register" && !lic)) {
      err.textContent = authMode === "register" ? "All fields are required." : "Enter username and password.";
      err.hidden = false;
      return;
    }
    err.hidden = true;
    btn.disabled = true;
    btnText.textContent = authMode === "register" ? "Creating account..." : "Signing in...";
    spin.hidden = false;
    postToHost({ type: "login", username: u });

    setTimeout(() => {
      btn.disabled = false;
      btnText.textContent = authMode === "register" ? "Create account" : "Sign in";
      spin.hidden = true;
      runSplash();
    }, 650);
  });

  function runSplash() {
    showScreen("screenSplash");
    const list = document.getElementById("stepsList");
    const status = document.getElementById("splashStatus");
    const pctEl = document.getElementById("splashPct");
    const bar = document.getElementById("barFill");
    const ring = document.getElementById("ringFill");
    const circ = 169.64;

    list.innerHTML = STEPS.map((s) => `<div class="step-row"><span class="step-dot"></span><span>${s.label}</span></div>`).join("");
    const rows = list.querySelectorAll(".step-row");

    STEPS.forEach((step, idx) => {
      setTimeout(() => {
        status.textContent = step.label;
        pctEl.textContent = `${step.pct}%`;
        bar.style.width = `${step.pct}%`;
        ring.style.strokeDashoffset = circ * (1 - step.pct / 100);
        rows.forEach((r, i) => {
          const done = i < idx || step.pct === 100;
          r.classList.toggle("done", done);
          r.classList.toggle("active", i === idx && step.pct < 100);
          r.querySelector(".step-dot").textContent = done ? "✓" : "";
        });
        postToHost({ type: "progress", step: idx + 1, label: step.label, pct: step.pct });
        if (idx === STEPS.length - 1) {
          setTimeout(() => {
            showScreen("screenHooked");
            postToHost({ type: "hooked" });
          }, 680);
        }
      }, idx * 720 + 200);
    });
  }

  document.getElementById("closeBtn").addEventListener("click", () => postToHost({ type: "close" }));
  document.getElementById("doneBtn").addEventListener("click", () => postToHost({ type: "complete" }));

  // Native frameless window dragging by the hero banner / titlebar
  const dragZone = document.querySelector(".hero-banner");
  if (dragZone) {
    dragZone.addEventListener("pointerdown", (e) => {
      if (e.button !== 0 || e.target.closest("button, input")) return;
      postToHost({ type: "drag" });
    });
  }
})();
