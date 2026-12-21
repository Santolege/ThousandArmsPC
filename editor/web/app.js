// Thousand Arms Studio v2 — Textured WebGL 3D TMD Viewer + NPC/Trigger 3D Pins + .TEX + Items + .OBJ->.TMD
(() => {
  const state = {
    project: {},
    locations: [],
    worldmap: { pins: [] },
    characters: [],
    items: [],
    quests: [],
    cutscenes: [],
    selLoc: 0,
    selPin: 0,
    selChar: 0,
    selItem: 0,
    selQuest: 0,
    selCutscene: 0,
    dlgPage: 1,
    dlgTotal: 0,
    dlgItems: [],
    selDlg: null,
    activeStm: "",
    activeTmd: "",
    activeFloorPoints: [],
    activeBounds: null,
    showNpcSprites: true,
    wmLoaded: false,
    wmShowPins: true,
    strPlaying: false,
    strTimer: null,
    strFrame: 0,
    strCount: 0,
    strDisc: 1,
    strPath: "",
    texStm: "DATA/BOIZ.STM",
    texFile: "TR-B-00.TEX",
  };

  const $ = (id) => document.getElementById(id);
  function toast(msg) {
    const t = $("toast");
    t.textContent = msg;
    t.classList.add("show");
    clearTimeout(toast._tm);
    toast._tm = setTimeout(() => t.classList.remove("show"), 2800);
  }
  async function apiGet(url) { return (await fetch(url)).json(); }
  async function apiPost(url, data) {
    return (await fetch(url, {
      method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(data),
    })).json();
  }

  // -------------------------------------------------------------------------
  // Textured WebGL 3D Viewport + 3D Diamond Beacons + Floating Labels
  // -------------------------------------------------------------------------
  class Textured3DViewport {
    constructor(canvas, hudEl, labelOverlayEl) {
      this.canvas = canvas;
      this.hud = hudEl;
      this.labelOverlay = labelOverlayEl;
      this.gl = canvas.getContext("webgl", { antialias: true });
      this.yaw = 0.7;
      this.pitch = 0.45;
      this.dist = 3200;
      this.target = [0, 0, 0];
      this.vertCount = 0;
      this.wireframe = false;
      this.useTex = true;
      this.hasTex = false;
      this.markers = [];
      this._initGL();
      this._bindControls();
    }

    _initGL() {
      const gl = this.gl;
      if (!gl) return;
      const vs = `
        attribute vec3 aPos;
        attribute vec3 aCol;
        attribute vec2 aUv;
        uniform mat4 uMvp;
        varying vec3 vCol;
        varying vec2 vUv;
        void main() {
          gl_Position = uMvp * vec4(aPos, 1.0);
          vCol = aCol;
          vUv = aUv;
        }`;
      const fs = `
        precision mediump float;
        uniform sampler2D uTex;
        uniform int uUseTex;
        varying vec3 vCol;
        varying vec2 vUv;
        void main() {
          if (uUseTex == 1) {
            vec4 t = texture2D(uTex, vUv);
            if (t.a < 0.1) discard;
            gl_FragColor = vec4(t.rgb * vCol, 1.0);
          } else {
            gl_FragColor = vec4(vCol, 1.0);
          }
        }`;
      const compile = (type, src) => {
        const s = gl.createShader(type);
        gl.shaderSource(s, src);
        gl.compileShader(s);
        return s;
      };
      this.prog = gl.createProgram();
      gl.attachShader(this.prog, compile(gl.VERTEX_SHADER, vs));
      gl.attachShader(this.prog, compile(gl.FRAGMENT_SHADER, fs));
      gl.linkProgram(this.prog);
      this.locPos = gl.getAttribLocation(this.prog, "aPos");
      this.locCol = gl.getAttribLocation(this.prog, "aCol");
      this.locUv  = gl.getAttribLocation(this.prog, "aUv");
      this.locMvp = gl.getUniformLocation(this.prog, "uMvp");
      this.locTex = gl.getUniformLocation(this.prog, "uTex");
      this.locUseTex = gl.getUniformLocation(this.prog, "uUseTex");

      this.bufPos = gl.createBuffer();
      this.bufCol = gl.createBuffer();
      this.bufUv  = gl.createBuffer();
      this.bufMkPos = gl.createBuffer();
      this.bufMkCol = gl.createBuffer();
      this.bufMkUv  = gl.createBuffer();

      this.texture = gl.createTexture();
      gl.bindTexture(gl.TEXTURE_2D, this.texture);
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, 1, 1, 0, gl.RGBA, gl.UNSIGNED_BYTE, new Uint8Array([255,255,255,255]));
    }

    _bindControls() {
      let drag = 0, lx = 0, ly = 0;
      const keys = new Set();
      let animRunning = false;

      const tickKeys = () => {
        if (keys.size === 0 || this.canvas.offsetParent === null) {
          animRunning = false;
          return;
        }
        const fast = keys.has("ShiftLeft") || keys.has("ShiftRight") ? 3.0 : 1.0;
        const step = Math.max(12, this.dist * 0.016) * fast;
        // Forward in XZ plane (away from eye toward target)
        const fx = -Math.sin(this.yaw), fz = -Math.cos(this.yaw);
        const rx =  Math.cos(this.yaw), rz = -Math.sin(this.yaw);
        let moved = false;
        if (keys.has("KeyW") || keys.has("ArrowUp"))    { this.target[0] += fx * step; this.target[2] += fz * step; moved = true; }
        if (keys.has("KeyS") || keys.has("ArrowDown"))  { this.target[0] -= fx * step; this.target[2] -= fz * step; moved = true; }
        if (keys.has("KeyD") || keys.has("ArrowRight")) { this.target[0] += rx * step; this.target[2] += rz * step; moved = true; }
        if (keys.has("KeyA") || keys.has("ArrowLeft"))  { this.target[0] -= rx * step; this.target[2] -= rz * step; moved = true; }
        if (keys.has("KeyE") || keys.has("Space"))      { this.target[1] += step * 0.7; moved = true; }
        if (keys.has("KeyQ") || keys.has("KeyC"))       { this.target[1] -= step * 0.7; moved = true; }
        if (moved) this.render();
        requestAnimationFrame(tickKeys);
      };

      window.addEventListener("keydown", (e) => {
        if (this.canvas.offsetParent === null) return;
        const tag = (document.activeElement && document.activeElement.tagName) || "";
        if (tag === "INPUT" || tag === "TEXTAREA" || tag === "SELECT") return;
        if (["KeyW","KeyA","KeyS","KeyD","KeyQ","KeyE","KeyC","Space","ArrowUp","ArrowDown","ArrowLeft","ArrowRight","ShiftLeft","ShiftRight"].includes(e.code)) {
          keys.add(e.code);
          if (!animRunning) { animRunning = true; requestAnimationFrame(tickKeys); }
        }
      });
      window.addEventListener("keyup", (e) => { keys.delete(e.code); });
      window.addEventListener("blur", () => { keys.clear(); });

      this.canvas.addEventListener("contextmenu", (e) => e.preventDefault());
      this.canvas.addEventListener("mousedown", (e) => { drag = (e.button === 2 || e.button === 1) ? 2 : 1; lx = e.clientX; ly = e.clientY; });
      window.addEventListener("mouseup", () => { drag = 0; });
      window.addEventListener("mousemove", (e) => {
        if (!drag) return;
        const dx = e.clientX - lx, dy = e.clientY - ly;
        lx = e.clientX; ly = e.clientY;
        if (drag === 1) {
          this.yaw += dx * 0.007;
          this.pitch = Math.max(-1.45, Math.min(1.45, this.pitch + dy * 0.007));
        } else {
          const s = this.dist * 0.0018;
          const rx = Math.cos(this.yaw), rz = -Math.sin(this.yaw);
          const fx = -Math.sin(this.yaw), fz = -Math.cos(this.yaw);
          this.target[0] -= (rx * dx - fx * dy) * s;
          this.target[2] -= (rz * dx - fz * dy) * s;
        }
        this.render();
      });
      this.canvas.addEventListener("wheel", (e) => {
        e.preventDefault();
        this.dist = Math.max(120, Math.min(40000, this.dist * (e.deltaY > 0 ? 1.14 : 0.88)));
        this.render();
      }, { passive: false });
    }

    setMesh(mesh) {
      const gl = this.gl;
      if (!gl || !mesh || !mesh.positions) return;
      const pos = new Float32Array(mesh.positions);
      const col = new Float32Array(mesh.colors);
      const uvs = new Float32Array(mesh.uvs || new Array((pos.length / 3) * 2).fill(0));
      this.vertCount = pos.length / 3;
      this.hasTex = !!mesh.has_textures && !!mesh.atlas_url;

      gl.bindBuffer(gl.ARRAY_BUFFER, this.bufPos);
      gl.bufferData(gl.ARRAY_BUFFER, pos, gl.STATIC_DRAW);
      gl.bindBuffer(gl.ARRAY_BUFFER, this.bufCol);
      gl.bufferData(gl.ARRAY_BUFFER, col, gl.STATIC_DRAW);
      gl.bindBuffer(gl.ARRAY_BUFFER, this.bufUv);
      gl.bufferData(gl.ARRAY_BUFFER, uvs, gl.STATIC_DRAW);

      const bmin = mesh.bounds_min || [-500, -500, -500];
      const bmax = mesh.bounds_max || [500, 500, 500];
      this.target = [(bmin[0]+bmax[0])*0.5, (bmin[1]+bmax[1])*0.5, (bmin[2]+bmax[2])*0.5];
      const diag = Math.hypot(bmax[0]-bmin[0], bmax[1]-bmin[1], bmax[2]-bmin[2]);
      this.dist = Math.max(400, diag * 1.05);
      this.yaw = 0.7;
      this.pitch = 0.45;

      if (this.hasTex) {
        const img = new Image();
        img.onload = () => {
          gl.bindTexture(gl.TEXTURE_2D, this.texture);
          gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
          gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.NEAREST);
          gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
          gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
          gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, gl.RGBA, gl.UNSIGNED_BYTE, img);
          this.render();
        };
        img.src = mesh.atlas_url + "&t=" + Date.now();
      }

      if (this.hud) {
        this.hud.textContent = t("hud_3d_full", {
          name: mesh.name || "TMD",
          tex: mesh.tex_name ? " + " + mesh.tex_name : "",
          tris: mesh.triangles,
        });
      }
      this.render();
    }

    setMarkers(pts) {
      this.markers = pts || [];
      this.render();
    }

    resetCamera() { this.yaw = 0.7; this.pitch = 0.45; this.render(); }

    render() {
      const gl = this.gl;
      if (!gl) return;
      const w = this.canvas.clientWidth || 640, h = this.canvas.clientHeight || 400;
      if (this.canvas.width !== w || this.canvas.height !== h) {
        this.canvas.width = w; this.canvas.height = h;
      }
      gl.viewport(0, 0, w, h);
      gl.clearColor(0.055, 0.075, 0.115, 1.0);
      gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
      gl.enable(gl.DEPTH_TEST);

      const eye = [
        this.target[0] + this.dist * Math.cos(this.pitch) * Math.sin(this.yaw),
        this.target[1] + this.dist * Math.sin(this.pitch),
        this.target[2] + this.dist * Math.cos(this.pitch) * Math.cos(this.yaw),
      ];
      const mvp = mulMat4(perspective(50 * Math.PI / 180, w / Math.max(1, h), 10, 120000), lookAt(eye, this.target, [0, 1, 0]));
      gl.useProgram(this.prog);
      gl.uniformMatrix4fv(this.locMvp, false, mvp);
      gl.activeTexture(gl.TEXTURE0);
      gl.bindTexture(gl.TEXTURE_2D, this.texture);
      gl.uniform1i(this.locTex, 0);

      if (this.vertCount > 0) {
        gl.uniform1i(this.locUseTex, (this.useTex && this.hasTex && !this.wireframe) ? 1 : 0);
        gl.bindBuffer(gl.ARRAY_BUFFER, this.bufPos);
        gl.enableVertexAttribArray(this.locPos);
        gl.vertexAttribPointer(this.locPos, 3, gl.FLOAT, false, 0, 0);
        gl.bindBuffer(gl.ARRAY_BUFFER, this.bufCol);
        gl.enableVertexAttribArray(this.locCol);
        gl.vertexAttribPointer(this.locCol, 3, gl.FLOAT, false, 0, 0);
        gl.bindBuffer(gl.ARRAY_BUFFER, this.bufUv);
        gl.enableVertexAttribArray(this.locUv);
        gl.vertexAttribPointer(this.locUv, 2, gl.FLOAT, false, 0, 0);
        gl.drawArrays(this.wireframe ? gl.LINES : gl.TRIANGLES, 0, this.vertCount);
      }

      // Draw 3D diamond beacon pillars for Spawn / NPCs / Triggers
      if (this.markers.length > 0) {
        const mp = [], mc = [], mu = [];
        const sz = Math.max(35, this.dist * 0.022);
        const hPin = sz * 2.4;
        for (const m of this.markers) {
          const x = m.x, y = m.y, z = m.z;
          const top = [x, y + hPin, z], bot = [x, y, z];
          const mid = [
            [x + sz, y + hPin * 0.55, z],
            [x, y + hPin * 0.55, z + sz],
            [x - sz, y + hPin * 0.55, z],
            [x, y + hPin * 0.55, z - sz],
          ];
          for (let k = 0; k < 4; k++) {
            const a = mid[k], b = mid[(k + 1) % 4];
            for (const p of [top, a, b, bot, b, a]) {
              mp.push(p[0], p[1], p[2]);
              mc.push(m.r, m.g, m.b);
              mu.push(0, 0);
            }
          }
        }
        gl.uniform1i(this.locUseTex, 0);
        gl.bindBuffer(gl.ARRAY_BUFFER, this.bufMkPos);
        gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(mp), gl.DYNAMIC_DRAW);
        gl.vertexAttribPointer(this.locPos, 3, gl.FLOAT, false, 0, 0);
        gl.bindBuffer(gl.ARRAY_BUFFER, this.bufMkCol);
        gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(mc), gl.DYNAMIC_DRAW);
        gl.vertexAttribPointer(this.locCol, 3, gl.FLOAT, false, 0, 0);
        gl.bindBuffer(gl.ARRAY_BUFFER, this.bufMkUv);
        gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(mu), gl.DYNAMIC_DRAW);
        gl.vertexAttribPointer(this.locUv, 2, gl.FLOAT, false, 0, 0);
        gl.drawArrays(gl.TRIANGLES, 0, mp.length / 3);
      }

      // Project floating 2D HTML labels & 3D NPC Sprite Billboards over markers
      if (this.labelOverlay) {
        this.labelOverlay.innerHTML = "";
        const hOff = Math.max(85, this.dist * 0.055);
        for (const m of this.markers) {
          const p = projectPoint(mvp, m.x, m.y + (m.spriteUrl ? 0 : hOff), m.z, w, h);
          if (!p) continue;
          if (m.spriteUrl) {
            const sprH = Math.max(28, Math.min(110, (125000 / Math.max(300, p[2]))));
            const wrap = document.createElement("div");
            wrap.className = "npc-billboard";
            wrap.style.left = p[0] + "px";
            wrap.style.top = p[1] + "px";
            wrap.innerHTML = `<div class="pin-label pin-${m.kind || "npc"}">${m.label || ""}</div><img src="${m.spriteUrl}" style="height:${Math.round(sprH)}px;" />`;
            this.labelOverlay.appendChild(wrap);
          } else {
            const div = document.createElement("div");
            div.className = "pin-label pin-" + (m.kind || "npc");
            div.style.left = p[0] + "px";
            div.style.top = p[1] + "px";
            div.textContent = m.label || "";
            this.labelOverlay.appendChild(div);
          }
        }
      }
    }
  }

  function projectPoint(m, x, y, z, w, h) {
    const cx = m[0]*x + m[4]*y + m[8]*z + m[12];
    const cy = m[1]*x + m[5]*y + m[9]*z + m[13];
    const cw = m[3]*x + m[7]*y + m[11]*z + m[15];
    if (cw <= 1e-4) return null;
    const ndcX = cx / cw, ndcY = cy / cw;
    if (ndcX < -1.1 || ndcX > 1.1 || ndcY < -1.1 || ndcY > 1.1) return null;
    return [(ndcX * 0.5 + 0.5) * w, (1 - (ndcY * 0.5 + 0.5)) * h, cw];
  }
  function perspective(fov, aspect, near, far) {
    const f = 1.0 / Math.tan(fov / 2), nf = 1 / (near - far);
    return new Float32Array([f / aspect,0,0,0, 0,f,0,0, 0,0,(far+near)*nf,-1, 0,0,2*far*near*nf,0]);
  }
  function lookAt(e, c, u) {
    let zx=e[0]-c[0], zy=e[1]-c[1], zz=e[2]-c[2];
    let zl=Math.hypot(zx,zy,zz)||1; zx/=zl; zy/=zl; zz/=zl;
    let xx=u[1]*zz-u[2]*zy, xy=u[2]*zx-u[0]*zz, xz=u[0]*zy-u[1]*zx;
    let xl=Math.hypot(xx,xy,xz)||1; xx/=xl; xy/=xl; xz/=xl;
    let yx=zy*xz-zz*xy, yy=zz*xx-zx*xz, yz=zx*xy-zy*xx;
    return new Float32Array([
      xx,yx,zx,0, xy,yy,zy,0, xz,yz,zz,0,
      -(xx*e[0]+xy*e[1]+xz*e[2]), -(yx*e[0]+yy*e[1]+yz*e[2]), -(zx*e[0]+zy*e[1]+zz*e[2]), 1
    ]);
  }
  function mulMat4(a, b) {
    const o = new Float32Array(16);
    for (let c = 0; c < 4; c++)
      for (let r = 0; r < 4; r++)
        o[c*4+r] = a[r]*b[c*4] + a[4+r]*b[c*4+1] + a[8+r]*b[c*4+2] + a[12+r]*b[c*4+3];
    return o;
  }

  let locVP, wmVP;

  // -------------------------------------------------------------------------
  // Tabs
  // -------------------------------------------------------------------------
  $("mainTabs").addEventListener("click", (e) => {
    const btn = e.target.closest(".tab");
    if (!btn) return;
    document.querySelectorAll(".tab").forEach((b) => b.classList.toggle("active", b === btn));
    document.querySelectorAll(".panel").forEach((p) => p.classList.toggle("active", p.id === "tab-" + btn.dataset.tab));
    if (btn.dataset.tab === "locations" && locVP) setTimeout(() => locVP.render(), 30);
    if (btn.dataset.tab === "worldmap") {
      if (!state.wmLoaded) loadFullWorldMap3D();
      else setTimeout(() => wmVP && wmVP.render(), 30);
    }
    if (btn.dataset.tab !== "cutscenes") stopStrPlayer();
    if (btn.dataset.tab === "dialogues" && state.dlgItems.length === 0) loadDialogues();
    if (btn.dataset.tab === "textures") loadTexStmList();
    if (btn.dataset.tab === "archives") loadArchiveFiles();
  });

  // -------------------------------------------------------------------------
  // 1. Locations 3D (Textured + NPC & Trigger 3D Beacons + .OBJ->.TMD)
  // -------------------------------------------------------------------------
  function renderLocationList() {
    const el = $("locationList"); el.innerHTML = "";
    state.locations.forEach((loc, i) => {
      const div = document.createElement("div");
      div.className = "list-item" + (i === state.selLoc ? " active" : "");
      div.innerHTML = `<strong>${loc.name}</strong><span class="sub">${loc.stm || t("loc_sub_new")} · NPC: ${(loc.npcs||[]).length} · ${t("loc_sub_trig")}: ${(loc.triggers||[]).length}</span>`;
      div.onclick = () => selectLocation(i);
      el.appendChild(div);
    });
  }

  async function selectLocation(idx) {
    state.selLoc = Math.max(0, Math.min(idx, state.locations.length - 1));
    renderLocationList();
    const loc = state.locations[state.selLoc]; if (!loc) return;
    $("locName").value = loc.name || "";
    $("locMapId").value = loc.map_id ?? 0;
    $("locType").value = loc.type || "town";
    $("locStm").value = loc.stm || "";
    $("locSpawnX").value = (loc.spawn || [0,0,0])[0];
    $("locSpawnY").value = (loc.spawn || [0,0,0])[1];
    $("locSpawnZ").value = (loc.spawn || [0,0,0])[2];
    $("locDesc").value = loc.description || "";
    renderLocSubLists(loc);

    const sel = $("locTmdSelect");
    sel.innerHTML = `<option>${t("loading_tmd")}</option>`;
    if (loc.stm) {
      const res = await apiGet(`/api/stm/list?disc=${loc.disc || 1}&stm=${encodeURIComponent(loc.stm)}`);
      const tmds = (res.items || []).filter((x) => x.ext === ".TMD" && x.size > 1024);
      sel.innerHTML = "";
      tmds.forEach((t) => {
        const o = document.createElement("option");
        o.value = t.name; o.textContent = `${t.name} (${Math.round(t.size / 1024)} KB)`;
        sel.appendChild(o);
      });
      if (tmds.length > 0) {
        const pick = loc.default_tmd && tmds.some((t) => t.name === loc.default_tmd) ? loc.default_tmd : tmds[0].name;
        sel.value = pick;
        loadLocationMesh(loc.disc || 1, loc.stm, pick);
      }
    }
  }

  async function loadLocationMesh(disc, stm, tmd) {
    state.activeStm = stm; state.activeTmd = tmd;
    $("locViewportTitle").textContent = `${stm} → ${tmd}`;
    const mesh = await apiGet(`/api/tmd/mesh?disc=${disc}&stm=${encodeURIComponent(stm)}&name=${encodeURIComponent(tmd)}`);
    if (!mesh.error) {
      state.activeFloorPoints = mesh.floor_points || [];
      state.activeBounds = { min: mesh.bounds_min, max: mesh.bounds_max };
      locVP.setMesh(mesh);
      autoSnapIfOutOfBounds();
      updateLocationMarkers();
    } else {
      $("glHud").textContent = t("err_tmd", { err: mesh.error });
    }
  }

  function pointInsideBounds(x, y, z, b) {
    if (!b || !b.min || !b.max) return true;
    const wx = x, wy = -y, wz = -z;
    const pad = 250;
    return wx >= b.min[0] - pad && wx <= b.max[0] + pad &&
           wy >= b.min[1] - pad && wy <= b.max[1] + pad &&
           wz >= b.min[2] - pad && wz <= b.max[2] + pad;
  }

  function snapLocationEntitiesToFloor(forceAll) {
    const loc = state.locations[state.selLoc];
    const fp = state.activeFloorPoints;
    if (!loc || !fp || fp.length === 0) return;
    let idx = 0;
    const nextPt = () => fp[(idx++) % fp.length];
    const sp = loc.spawn || [0, 0, 0];
    if (forceAll || !pointInsideBounds(sp[0], sp[1], sp[2], state.activeBounds)) {
      const p = nextPt();
      loc.spawn = [p[0], p[1], p[2]];
      $("locSpawnX").value = p[0]; $("locSpawnY").value = p[1]; $("locSpawnZ").value = p[2];
    }
    (loc.npcs || []).forEach((n) => {
      if (forceAll || !pointInsideBounds(n.x || 0, n.y || 0, n.z || 0, state.activeBounds)) {
        const p = nextPt();
        n.x = p[0]; n.y = p[1]; n.z = p[2];
      }
    });
    (loc.triggers || []).forEach((t) => {
      if (forceAll || !pointInsideBounds(t.x || 0, t.y || 0, t.z || 0, state.activeBounds)) {
        const p = nextPt();
        t.x = p[0]; t.y = p[1]; t.z = p[2];
      }
    });
    renderLocSubLists(loc);
    updateLocationMarkers();
  }
  function autoSnapIfOutOfBounds() { snapLocationEntitiesToFloor(false); }

  function updateLocationMarkers() {
    const loc = state.locations[state.selLoc];
    if (!loc || !locVP) return;
    const pts = [];
    const sp = loc.spawn || [0, 0, 0];
    pts.push({
      x: sp[0], y: -sp[1], z: -sp[2], r: 0.12, g: 0.92, b: 0.45, kind: "spawn", label: t("spawn_label"),
      spriteUrl: state.showNpcSprites ? "/api/char/sprite?slot=0" : null,
    });
    (loc.npcs || []).forEach((n, i) => {
      const slot = (n.sprite_slot !== undefined && n.sprite_slot !== null) ? n.sprite_slot : ((i % 8) + 1);
      pts.push({
        x: n.x || 0, y: -(n.y || 0), z: -(n.z || 0), r: 1.0, g: 0.78, b: 0.12, kind: "npc",
        label: "NPC: " + (n.name || ""),
        spriteUrl: state.showNpcSprites ? `/api/char/sprite?slot=${slot}` : null,
      });
    });
    (loc.triggers || []).forEach((t) => pts.push({
      x: t.x || 0, y: -(t.y || 0), z: -(t.z || 0), r: 0.22, g: 0.78, b: 1.0, kind: "trigger", label: "⚡ " + (t.name || "")
    }));
    locVP.setMarkers(pts);
  }

  function renderLocSubLists(loc) {
    const nl = $("locNpcList"); nl.innerHTML = "";
    (loc.npcs || []).forEach((n, i) => {
      const slot = (n.sprite_slot !== undefined && n.sprite_slot !== null) ? n.sprite_slot : ((i % 8) + 1);
      const d = document.createElement("div"); d.className = "mini-card";
      d.innerHTML = `<div class="form-row" style="align-items:center;">
          <img class="char-thumb" src="/api/char/sprite?slot=${slot}" style="flex:0 0 auto;" />
          <input value="${n.name}" data-k="name" />
          <input type="number" min="0" max="13" value="${slot}" data-k="sprite_slot" title="${t("title_chr_sprite")}" style="max-width:52px;" />
          <button class="btn btn-xs btn-danger" style="flex:0 0 auto;">×</button>
        </div>
        <div class="form-row"><input type="number" value="${n.x}" data-k="x" /><input type="number" value="${n.y}" data-k="y" /><input type="number" value="${n.z}" data-k="z" /></div>`;
      d.querySelectorAll("input").forEach((inp) => inp.oninput = () => {
        n[inp.dataset.k] = inp.type === "number" ? Number(inp.value) : inp.value;
        if (inp.dataset.k === "sprite_slot") d.querySelector("img").src = `/api/char/sprite?slot=${n.sprite_slot}`;
        updateLocationMarkers();
      });
      d.querySelector("button").onclick = () => { loc.npcs.splice(i, 1); renderLocSubLists(loc); updateLocationMarkers(); renderLocationList(); };
      nl.appendChild(d);
    });

    const tl = $("locTriggerList"); tl.innerHTML = "";
    (loc.triggers || []).forEach((t, i) => {
      const d = document.createElement("div"); d.className = "mini-card";
      d.innerHTML = `<div class="form-row"><input value="${t.name}" data-k="name" /><button class="btn btn-xs btn-danger" style="flex:0 0 auto;">×</button></div>
        <div class="form-row"><input type="number" value="${t.x||0}" data-k="x" /><input type="number" value="${t.y||0}" data-k="y" /><input type="number" value="${t.z||0}" data-k="z" /></div>
        <div class="form-row"><input value="${t.target || ""}" data-k="target" placeholder="${window.t("ph_trigger_target")}" /></div>`;
      d.querySelectorAll("input").forEach((inp) => inp.oninput = () => {
        t[inp.dataset.k] = inp.type === "number" ? Number(inp.value) : inp.value;
        updateLocationMarkers();
      });
      d.querySelector("button").onclick = () => { loc.triggers.splice(i, 1); renderLocSubLists(loc); updateLocationMarkers(); renderLocationList(); };
      tl.appendChild(d);
    });
  }

  function syncLocFromForm() {
    const loc = state.locations[state.selLoc]; if (!loc) return;
    loc.name = $("locName").value; loc.map_id = Number($("locMapId").value) || 0;
    loc.type = $("locType").value; loc.stm = $("locStm").value;
    loc.spawn = [Number($("locSpawnX").value)||0, Number($("locSpawnY").value)||0, Number($("locSpawnZ").value)||0];
    loc.description = $("locDesc").value;
    renderLocationList(); updateLocationMarkers();
  }
  ["locName","locMapId","locType","locStm","locSpawnX","locSpawnY","locSpawnZ","locDesc"].forEach((id) => $(id).addEventListener("input", syncLocFromForm));

  $("locTmdSelect").onchange = () => {
    const loc = state.locations[state.selLoc];
    if (loc) loadLocationMesh(loc.disc || 1, loc.stm, $("locTmdSelect").value);
  };
  $("btnToggleTex").onclick = () => {
    locVP.useTex = !locVP.useTex;
    $("btnToggleTex").textContent = locVP.useTex ? t("btn_tex_on") : t("btn_tex_off");
    locVP.render();
  };
  $("btnToggleNpcSprites").onclick = () => {
    state.showNpcSprites = !state.showNpcSprites;
    $("btnToggleNpcSprites").textContent = state.showNpcSprites ? t("btn_npc_sprites_on") : t("btn_npc_sprites_off");
    updateLocationMarkers();
  };
  $("btnSnapFloor").onclick = () => {
    snapLocationEntitiesToFloor(true);
    toast(t("toast_snapped"));
  };
  $("btnWireframe").onclick = () => { locVP.wireframe = !locVP.wireframe; locVP.render(); };
  $("btnResetCam").onclick = () => locVP.resetCamera();
  $("btnExportObj").onclick = () => {
    const loc = state.locations[state.selLoc];
    if (state.activeStm && state.activeTmd)
      window.open(`/api/tmd/export_obj?disc=${loc?.disc || 1}&stm=${encodeURIComponent(state.activeStm)}&name=${encodeURIComponent(state.activeTmd)}`, "_blank");
  };
  $("btnImportObj").onclick = () => $("objFileInput").click();
  $("objFileInput").onchange = async (e) => {
    const f = e.target.files[0]; if (!f) return;
    const obj_text = await f.text();
    const loc = state.locations[state.selLoc];
    const r = await apiPost("/api/tmd/import_obj", { stm: state.activeStm || loc.stm, name: state.activeTmd || "CUSTOM.TMD", obj_text });
    if (r.ok) {
      toast(t("toast_obj_imported", { bytes: r.bytes }));
      loadLocationMesh(loc.disc || 1, state.activeStm || loc.stm, state.activeTmd || "CUSTOM.TMD");
    } else {
      toast(t("toast_obj_err", { err: r.error }));
    }
    e.target.value = "";
  };
  $("btnAddLocation").onclick = () => {
    const n = state.locations.length + 1;
    state.locations.push({
      id: `loc_custom_${Date.now()}`, name: t("new_loc_name", { n }), stm: "DATA/BOIZ.STM", default_tmd: "TR-B-00.TMD",
      map_id: 100 + n, disc: 1, type: "town", custom: true, spawn: [1680,0,4690], ambient: "#a5b4fc", description: t("new_loc_desc"), npcs: [], triggers: []
    });
    selectLocation(state.locations.length - 1);
    toast(t("toast_loc_added"));
  };
  $("btnAddLocNpc").onclick = () => {
    const loc = state.locations[state.selLoc]; if (!loc) return;
    loc.npcs = loc.npcs || [];
    const tx = Math.round(locVP.target[0]), ty = Math.round(-locVP.target[1]), tz = Math.round(-locVP.target[2]);
    loc.npcs.push({ name: `NPC #${loc.npcs.length + 1}`, x: tx, y: ty, z: tz, dialogue_hash: "" });
    renderLocSubLists(loc); updateLocationMarkers(); renderLocationList();
    toast(t("toast_npc_placed"));
  };
  $("btnAddLocTrigger").onclick = () => {
    const loc = state.locations[state.selLoc]; if (!loc) return;
    loc.triggers = loc.triggers || [];
    const tx = Math.round(locVP.target[0]), ty = Math.round(-locVP.target[1]), tz = Math.round(-locVP.target[2]);
    loc.triggers.push({ name: t("new_trigger_name", { n: loc.triggers.length + 1 }), x: tx, y: ty, z: tz, target: "worldmap" });
    renderLocSubLists(loc); updateLocationMarkers(); renderLocationList();
    toast(t("toast_trigger_placed"));
  };

  // -------------------------------------------------------------------------
  // 2. Full 3D World Map (All 280 tiles + WM_COM/WM_SYM textures + 3D Triggers/Entrances)
  // -------------------------------------------------------------------------
  function renderPinList() {
    const el = $("pinList"); el.innerHTML = "";
    (state.worldmap.pins || []).forEach((p, i) => {
      const d = document.createElement("div");
      d.className = "list-item" + (i === state.selPin ? " active" : "");
      d.innerHTML = `<strong>${p.name}</strong><span class="sub">(${p.x}, ${p.y}, ${p.z||0}) · ${p.type}</span>`;
      d.onclick = () => selectPin(i);
      el.appendChild(d);
    });
    const sel = $("pinLocation"); sel.innerHTML = "";
    state.locations.forEach((l) => { const o = document.createElement("option"); o.value = l.id; o.textContent = l.name; sel.appendChild(o); });
  }
  function updateWorldMapMarkers() {
    if (!wmVP) return;
    if (!state.wmShowPins) { wmVP.setMarkers([]); return; }
    const pts = (state.worldmap.pins || []).map((p, i) => {
      const isSel = i === state.selPin;
      const col = p.type === "dungeon" ? [0.75, 0.35, 1.0] : (p.type === "trigger" ? [1.0, 0.8, 0.15] : [0.22, 0.82, 1.0]);
      return {
        x: p.x || 0, y: p.y || 40, z: p.z || 0,
        r: isSel ? 1.0 : col[0], g: isSel ? 1.0 : col[1], b: isSel ? 1.0 : col[2],
        kind: p.type === "trigger" ? "npc" : (p.type === "town" ? "spawn" : "trigger"),
        label: (isSel ? "▶ " : "") + p.name,
      };
    });
    wmVP.setMarkers(pts);
  }
  function selectPin(idx) {
    const pins = state.worldmap.pins || [];
    state.selPin = Math.max(0, Math.min(idx, pins.length - 1));
    renderPinList();
    const p = pins[state.selPin]; if (!p) return;
    $("pinName").value = p.name || ""; $("pinLocation").value = p.location_id || "";
    $("pinX").value = p.x ?? 0; $("pinY").value = p.y ?? 40; $("pinZ").value = p.z ?? 0;
    $("pinType").value = p.type || "town"; $("pinFlag").value = p.flag ?? 0; $("pinUnlocked").checked = !!p.unlocked;
    if (wmVP && state.wmLoaded) {
      wmVP.target = [p.x || 0, p.y || 40, p.z || 0];
      updateWorldMapMarkers();
    }
  }
  ["pinName","pinLocation","pinX","pinY","pinZ","pinType","pinFlag","pinUnlocked"].forEach((id) => {
    $(id).addEventListener("input", () => {
      const p = (state.worldmap.pins || [])[state.selPin]; if (!p) return;
      p.name = $("pinName").value; p.location_id = $("pinLocation").value;
      p.x = Number($("pinX").value)||0; p.y = Number($("pinY").value)||0; p.z = Number($("pinZ").value)||0;
      p.type = $("pinType").value; p.flag = Number($("pinFlag").value)||0; p.unlocked = $("pinUnlocked").checked;
      renderPinList(); updateWorldMapMarkers();
    });
  });
  $("btnAddPin").onclick = () => {
    const tx = wmVP ? Math.round(wmVP.target[0]) : 0;
    const ty = wmVP ? Math.round(Math.max(30, wmVP.target[1])) : 40;
    const tz = wmVP ? Math.round(wmVP.target[2]) : 0;
    state.worldmap.pins.push({ id: `pin_${Date.now()}`, name: t("new_pin_name"), location_id: state.locations[0]?.id || "", x: tx, y: ty, z: tz, type: "town", unlocked: true, flag: 0 });
    selectPin(state.worldmap.pins.length - 1);
    toast(t("toast_pin_added"));
  };
  $("btnDelPin").onclick = () => { state.worldmap.pins.splice(state.selPin, 1); selectPin(0); updateWorldMapMarkers(); };
  $("btnSaveWm").onclick = async () => { await apiPost("/api/save/worldmap", state.worldmap); toast(t("toast_wm_saved")); };
  $("btnWmToggleTex").onclick = () => { wmVP.useTex = !wmVP.useTex; $("btnWmToggleTex").textContent = wmVP.useTex ? t("btn_tex_on") : t("btn_tex_off"); wmVP.render(); };
  $("btnWmTogglePins").onclick = () => { state.wmShowPins = !state.wmShowPins; $("btnWmTogglePins").textContent = state.wmShowPins ? t("btn_wm_pins_on") : t("btn_wm_pins_off"); updateWorldMapMarkers(); };
  $("btnWmWire").onclick = () => { wmVP.wireframe = !wmVP.wireframe; wmVP.render(); };
  $("btnWmReset").onclick = () => { wmVP.target = [0, 0, 0]; wmVP.dist = 5200; wmVP.yaw = 0.25; wmVP.pitch = 0.72; wmVP.render(); };
  $("btnWmPlaceHere").onclick = () => {
    const p = (state.worldmap.pins || [])[state.selPin]; if (!p || !wmVP) return;
    p.x = Math.round(wmVP.target[0]); p.y = Math.round(Math.max(30, wmVP.target[1])); p.z = Math.round(wmVP.target[2]);
    $("pinX").value = p.x; $("pinY").value = p.y; $("pinZ").value = p.z;
    renderPinList(); updateWorldMapMarkers();
    toast(t("toast_pin_moved", { name: p.name }));
  };
  async function loadFullWorldMap3D() {
    state.wmLoaded = true;
    $("wmGlHud").textContent = t("wm_hud_stitching");
    const mesh = await apiGet("/api/worldmap/full3d");
    if (!mesh.error) {
      wmVP.setMesh(mesh);
      wmVP.dist = 5400;
      wmVP.pitch = 0.72;
      wmVP.yaw = 0.2;
      updateWorldMapMarkers();
    } else {
      $("wmGlHud").textContent = t("wm_err", { err: mesh.error });
    }
  }

  // -------------------------------------------------------------------------
  // 3. Characters
  // -------------------------------------------------------------------------
  function renderCharList() {
    const el = $("charList"); el.innerHTML = "";
    state.characters.forEach((c, i) => {
      const sid = c.sprite_id !== undefined ? c.sprite_id : (c.slot ?? i);
      const d = document.createElement("div");
      d.className = "list-item char-list-item" + (i === state.selChar ? " active" : "");
      d.innerHTML = `<img class="char-thumb" src="/api/char/sprite?slot=${sid}" />
        <div style="min-width:0;flex:1;"><strong>${c.name}</strong><div class="sub">${c.role} · LVL ${c.level} · HP ${c.max_hp}${c.override_ram ? " · [RAM]" : ""}</div></div>`;
      d.onclick = () => selectChar(i);
      el.appendChild(d);
    });
  }
  function selectChar(idx) {
    state.selChar = Math.max(0, Math.min(idx, state.characters.length - 1));
    renderCharList();
    const c = state.characters[state.selChar]; if (!c) return;
    const sid = c.sprite_id !== undefined ? c.sprite_id : (c.slot ?? state.selChar);
    $("charEditorTitle").textContent = t("char_editor_title_named", { name: c.name });
    $("charSpriteImg").src = `/api/char/sprite?slot=${sid}`;
    $("charName").value = c.name||""; $("charRole").value = c.role||"party";
    $("charSlot").value = c.slot??0; $("charSpriteId").value = sid; $("charLevel").value = c.level??1;
    $("charHp").value = c.hp??100; $("charMaxHp").value = c.max_hp??100;
    $("charEp").value = c.ep??40; $("charMaxEp").value = c.max_ep??40;
    $("charAtk").value = c.atk??20; $("charDef").value = c.def??15; $("charSpd").value = c.spd??15;
    $("charIntimacy").value = c.intimacy??0; $("charBio").value = c.bio||"";
    $("charOverrideRam").checked = !!c.override_ram;
  }
  function syncChar() {
    const c = state.characters[state.selChar]; if (!c) return;
    c.name = $("charName").value; c.role = $("charRole").value;
    c.slot = Number($("charSlot").value)||0; c.sprite_id = Number($("charSpriteId").value)||0; c.level = Number($("charLevel").value)||1;
    $("charSpriteImg").src = `/api/char/sprite?slot=${c.sprite_id}`;
    c.hp = Number($("charHp").value)||1; c.max_hp = Number($("charMaxHp").value)||1;
    c.ep = Number($("charEp").value)||0; c.max_ep = Number($("charMaxEp").value)||0;
    c.atk = Number($("charAtk").value)||1; c.def = Number($("charDef").value)||1;
    c.spd = Number($("charSpd").value)||1; c.intimacy = Number($("charIntimacy").value)||0;
    c.bio = $("charBio").value; c.override_ram = $("charOverrideRam").checked;
    renderCharList();
  }
  ["charName","charRole","charSlot","charSpriteId","charLevel","charHp","charMaxHp","charEp","charMaxEp","charAtk","charDef","charSpd","charIntimacy","charBio","charOverrideRam"].forEach((id) => $(id).addEventListener("input", syncChar));
  $("btnAddChar").onclick = () => { state.characters.push({ id:`char_${Date.now()}`, slot:state.characters.length, name:t("new_char_name"), role:"npc", level:10, hp:150, max_hp:150, ep:60, max_ep:60, atk:25, def:20, spd:20, intimacy:0, override_ram:false, bio:"" }); selectChar(state.characters.length-1); };
  $("btnDelChar").onclick = () => { state.characters.splice(state.selChar, 1); selectChar(0); };
  $("btnSaveChars").onclick = async () => { await apiPost("/api/save/characters", state.characters); toast(t("toast_chars_saved")); };

  // -------------------------------------------------------------------------
  // 3B. Items, Weapons & Spells
  // -------------------------------------------------------------------------
  function renderItemList() {
    const el = $("itemList"); el.innerHTML = "";
    const q = ($("itemSearch")?.value || "").toLowerCase().trim();
    const catF = $("itemCatFilter")?.value || "";
    state.items.forEach((it, i) => {
      if (catF && it.category !== catF) return;
      if (q && !(it.name || "").toLowerCase().includes(q) && !(it.desc || "").toLowerCase().includes(q) && !String(it.id).includes(q)) return;
      const d = document.createElement("div");
      d.className = "list-item" + (i === state.selItem ? " active" : "");
      d.innerHTML = `<strong>${it.name}</strong><span class="sub">ID ${it.id} · ${it.category}${it.give_in_ram ? " · " + t("badge_give") : ""}</span>`;
      d.onclick = () => selectItem(i);
      el.appendChild(d);
    });
  }
  $("itemSearch")?.addEventListener("input", renderItemList);
  $("itemCatFilter")?.addEventListener("change", renderItemList);
  function selectItem(idx) {
    state.selItem = Math.max(0, Math.min(idx, state.items.length - 1));
    renderItemList();
    const it = state.items[state.selItem]; if (!it) return;
    $("itName").value = it.name||""; $("itCat").value = it.category||"item";
    $("itId").value = it.id??1; $("itPower").value = it.power??0;
    $("itPrice").value = it.price??0; $("itQty").value = it.qty??1;
    $("itDesc").value = it.desc||""; $("itGiveRam").checked = !!it.give_in_ram;
  }
  ["itName","itCat","itId","itPower","itPrice","itQty","itDesc","itGiveRam"].forEach((id) => {
    $(id).addEventListener("input", () => {
      const it = state.items[state.selItem]; if (!it) return;
      it.name = $("itName").value; it.category = $("itCat").value;
      it.id = Number($("itId").value)||0; it.power = Number($("itPower").value)||0;
      it.price = Number($("itPrice").value)||0; it.qty = Number($("itQty").value)||1;
      it.desc = $("itDesc").value; it.give_in_ram = $("itGiveRam").checked;
      renderItemList();
    });
  });
  $("btnAddItem").onclick = () => { state.items.push({ id: 10, name: t("new_item_name"), category: "weapon", power: 100, price: 500, qty: 1, give_in_ram: false, desc: "" }); selectItem(state.items.length-1); };
  $("btnDelItem").onclick = () => { state.items.splice(state.selItem, 1); selectItem(0); };
  $("btnSaveItems").onclick = async () => { await apiPost("/api/save/items", state.items); toast(t("toast_items_saved")); };

  // -------------------------------------------------------------------------
  // 4. Dialogues
  // -------------------------------------------------------------------------
  async function loadDialogues() {
    const q = encodeURIComponent($("dlgSearch").value || "");
    const mod = encodeURIComponent($("dlgModule").value || "");
    const ed = $("dlgOnlyEdited").checked ? "1" : "0";
    const res = await apiGet(`/api/dialogues?q=${q}&module=${mod}&edited=${ed}&page=${state.dlgPage}&limit=40`);
    state.dlgTotal = res.total || 0; state.dlgItems = res.items || [];
    const sel = $("dlgModule");
    if (sel.options.length <= 1 && res.modules) res.modules.forEach((m) => { const o = document.createElement("option"); o.value = m; o.textContent = m; sel.appendChild(o); });
    const maxP = Math.max(1, Math.ceil(state.dlgTotal / 40));
    $("dlgPageInfo").textContent = t("dlg_page_info", { page: state.dlgPage, max: maxP, total: state.dlgTotal });
    const el = $("dlgList"); el.innerHTML = "";
    state.dlgItems.forEach((d) => {
      const div = document.createElement("div");
      div.className = "list-item" + (state.selDlg && state.selDlg.hash === d.hash ? " active" : "");
      const curLang = getLang();
      const previewTxt = (curLang === "ru" ? (d.ru || d.en) : curLang === "uk" ? (d.uk || d.en) : (d.en || d.ru)) || t("empty_paren");
      div.innerHTML = `<strong>${previewTxt.slice(0, 72)}</strong><span class="sub">${d.module} · ${d.hash}${d.edited ? " · " + t("badge_edited") : ""}</span>`;
      div.onclick = () => {
        state.selDlg = d; $("dlgHash").value = d.hash; $("dlgMod").value = d.module;
        $("dlgEn").value = d.en||""; $("dlgRu").value = d.ru||""; $("dlgUk").value = d.uk||"";
        updateDlgPreview();
        document.querySelectorAll("#dlgList .list-item").forEach((x) => x.classList.toggle("active", x === div));
      };
      el.appendChild(div);
    });
  }
  function updateDlgPreview() {
    const txt = ($("dlgRu").value || $("dlgEn").value || "").replaceAll("{TRI}", "▲").replaceAll("{CIR}", "●").replaceAll("{CRS}", "✕").replaceAll("{SQR}", "■");
    $("dlgPreviewBox").textContent = txt || t("empty_paren");
  }
  $("dlgRu").oninput = updateDlgPreview; $("dlgEn").oninput = updateDlgPreview;
  $("dlgSearch").oninput = () => { state.dlgPage = 1; loadDialogues(); };
  $("dlgModule").onchange = () => { state.dlgPage = 1; loadDialogues(); };
  $("dlgOnlyEdited").onchange = () => { state.dlgPage = 1; loadDialogues(); };
  $("dlgPrev").onclick = () => { if (state.dlgPage > 1) { state.dlgPage--; loadDialogues(); } };
  $("dlgNext").onclick = () => { if (state.dlgPage * 40 < state.dlgTotal) { state.dlgPage++; loadDialogues(); } };
  $("btnNewDialogue").onclick = () => { state.selDlg = { hash:"", module:"CUSTOM", en:"", ru:"", uk:"" }; $("dlgHash").value=t("auto_paren"); $("dlgMod").value="CUSTOM"; $("dlgEn").value=""; $("dlgRu").value=""; $("dlgUk").value=""; updateDlgPreview(); };
  $("btnSaveDlg").onclick = async () => {
    const hv = $("dlgHash").value;
    const isAuto = hv === t("auto_paren") || hv === "(auto)" || hv === "(авто)";
    const r = await apiPost("/api/save/dialogue", { hash: isAuto ? "" : hv, module: $("dlgMod").value||"CUSTOM", en:$("dlgEn").value, ru:$("dlgRu").value, uk:$("dlgUk").value });
    if (r.ok) { $("dlgHash").value = r.item.hash; toast(t("toast_dlg_saved")); loadDialogues(); }
  };

  // -------------------------------------------------------------------------
  // 5. Quests & Events
  // -------------------------------------------------------------------------
  function renderQuestList() {
    const el = $("questList"); el.innerHTML = "";
    state.quests.forEach((q, i) => {
      const d = document.createElement("div");
      d.className = "list-item" + (i === state.selQuest ? " active" : "");
      d.innerHTML = `<strong>${q.title}</strong><span class="sub">${q.enabled ? t("status_on") : t("status_off")} · ${q.trigger_type}: ${q.trigger_value}</span>`;
      d.onclick = () => selectQuest(i); el.appendChild(d);
    });
  }
  function selectQuest(idx) {
    state.selQuest = Math.max(0, Math.min(idx, state.quests.length - 1));
    renderQuestList();
    const q = state.quests[state.selQuest]; if (!q) return;
    $("qTitle").value = q.title||""; $("qEnabled").checked = !!q.enabled;
    $("qTriggerType").value = q.trigger_type||"hotkey"; $("qTriggerVal").value = q.trigger_value||""; $("qDesc").value = q.description||"";
    renderQuestActions(q);
  }
  function renderQuestActions(q) {
    const el = $("qActionList"); el.innerHTML = "";
    (q.actions || []).forEach((a, i) => {
      const d = document.createElement("div"); d.className = "mini-card";
      d.innerHTML = `<div class="form-row"><select>
        <option value="show_osd">${t("act_show_osd")}</option><option value="give_gp">${t("act_give_gp")}</option>
        <option value="heal_party">${t("act_heal_party")}</option><option value="set_intimacy">${t("act_set_intimacy")}</option>
        <option value="play_cutscene">${t("act_play_cutscene")}</option></select>
        <input value="${a.param || ""}" placeholder="${t("ph_param")}" /><button class="btn btn-xs btn-danger" style="flex:0 0 auto;">×</button></div>`;
      const sel = d.querySelector("select"); sel.value = a.type||"show_osd"; sel.onchange = () => { a.type = sel.value; };
      d.querySelector("input").oninput = (e) => { a.param = e.target.value; };
      d.querySelector("button").onclick = () => { q.actions.splice(i, 1); renderQuestActions(q); };
      el.appendChild(d);
    });
  }
  ["qTitle","qEnabled","qTriggerType","qTriggerVal","qDesc"].forEach((id) => {
    $(id).addEventListener("input", () => {
      const q = state.quests[state.selQuest]; if (!q) return;
      q.title = $("qTitle").value; q.enabled = $("qEnabled").checked;
      q.trigger_type = $("qTriggerType").value; q.trigger_value = $("qTriggerVal").value; q.description = $("qDesc").value;
      renderQuestList();
    });
  });
  $("btnAddQuest").onclick = () => { state.quests.push({ id:`quest_${Date.now()}`, title:t("new_quest_title"), enabled:true, trigger_type:"hotkey", trigger_value:"F11", description:"", actions:[{type:"show_osd", param:t("new_quest_osd")}] }); selectQuest(state.quests.length-1); };
  $("btnAddAction").onclick = () => { const q = state.quests[state.selQuest]; if (!q) return; q.actions = q.actions||[]; q.actions.push({type:"show_osd", param:""}); renderQuestActions(q); };
  $("btnDelQuest").onclick = () => { state.quests.splice(state.selQuest, 1); selectQuest(0); };
  $("btnSaveQuests").onclick = async () => { await apiPost("/api/save/quests_events", state.quests); toast(t("toast_quests_saved")); };

  // -------------------------------------------------------------------------
  // 5B. Visual .TEX Texture Editor
  // -------------------------------------------------------------------------
  async function loadTexStmList() {
    const el = $("texStmList");
    if (el.children.length > 0) return;
    const res = await apiGet("/api/disc/files?disc=1");
    const stms = (res.files || []).filter((f) => f.path.toUpperCase().endsWith(".STM"));
    stms.forEach((f) => {
      const d = document.createElement("div"); d.className = "list-item";
      d.innerHTML = `<strong>${f.path}</strong>`;
      d.onclick = () => loadTexFilesForStm(f.path);
      el.appendChild(d);
    });
    loadTexFilesForStm("DATA/BOIZ.STM");
  }
  async function loadTexFilesForStm(stm) {
    state.texStm = stm;
    const res = await apiGet(`/api/stm/list?disc=1&stm=${encodeURIComponent(stm)}`);
    const texes = (res.items || []).filter((x) => x.ext === ".TEX");
    const el = $("texFileList"); el.innerHTML = "";
    texes.forEach((t) => {
      const d = document.createElement("div"); d.className = "list-item";
      d.innerHTML = `<strong>${t.name}</strong><span class="sub">${Math.round(t.size/1024)} KB</span>`;
      d.onclick = () => loadTexBlocks(stm, t.name);
      el.appendChild(d);
    });
    if (texes.length > 0) loadTexBlocks(stm, texes[0].name);
  }
  async function loadTexBlocks(stm, name) {
    state.texFile = name;
    $("texEditorTitle").textContent = t("tex_editor_title_named", { stm, name });
    const res = await apiGet(`/api/tex/blocks?disc=1&stm=${encodeURIComponent(stm)}&name=${encodeURIComponent(name)}`);
    const grid = $("texBlocksGrid"); grid.innerHTML = "";
    (res.blocks || []).forEach((b) => {
      const card = document.createElement("div"); card.className = "tex-card";
      const imgUrl = `/api/tex/block_png?disc=1&stm=${encodeURIComponent(stm)}&name=${encodeURIComponent(name)}&bidx=${b.bidx}`;
      card.innerHTML = `<img src="${imgUrl}" loading="lazy" />
        <div class="tex-meta">${t("tex_block_meta", { idx: b.bidx, vx: b.vx, vy: b.vy, vw: b.vw, vh: b.vh })}</div>
        <div class="row-gap">
          <a class="btn btn-xs" style="text-decoration:none;" href="${imgUrl}" download="${name}_b${b.bidx}.png">${t("btn_download_png")}</a>
          <button class="btn btn-xs btn-primary">${t("btn_replace_png")}</button>
          <input type="file" accept=".png" class="hidden" />
        </div>`;
      const finp = card.querySelector("input");
      card.querySelector("button").onclick = () => finp.click();
      finp.onchange = async (e) => {
        const f = e.target.files[0]; if (!f) return;
        const buf = await f.arrayBuffer();
        let bin = ""; const bytes = new Uint8Array(buf);
        for (let i = 0; i < bytes.length; i += 8192) bin += String.fromCharCode(...bytes.subarray(i, i + 8192));
        const r = await apiPost("/api/tex/upload_override", { stm, name, bidx: b.bidx, data_b64: btoa(bin) });
        if (r.ok) {
          card.querySelector("img").src = URL.createObjectURL(f);
          toast(t("toast_tex_saved", { idx: b.bidx }));
        }
      };
      grid.appendChild(card);
    });
  }

  // -------------------------------------------------------------------------
  // 6. Cutscenes
  // -------------------------------------------------------------------------
  function renderCutsceneList() {
    const el = $("cutsceneList"); el.innerHTML = "";
    state.cutscenes.forEach((c, i) => {
      const d = document.createElement("div");
      d.className = "list-item" + (i === state.selCutscene ? " active" : "");
      d.innerHTML = `<strong>${c.name}</strong><span class="sub">Disc ${c.disc || 1} · ${c.replacement_file ? t("cs_replacement", { file: c.replacement_file }) : c.path}</span>`;
      d.onclick = () => selectCutscene(i); el.appendChild(d);
    });
  }
  function stopStrPlayer() {
    state.strPlaying = false;
    if (state.strTimer) { clearTimeout(state.strTimer); state.strTimer = null; }
    const au = $("csStrAudio");
    if (au) au.pause();
    if ($("btnStrPlay")) $("btnStrPlay").textContent = t("btn_str_play");
  }
  function showStrFrame(f, syncAudio = true) {
    if (state.strCount <= 0) return;
    state.strFrame = Math.max(0, Math.min(f, state.strCount - 1));
    $("strScrubber").value = state.strFrame;
    $("strFrameInfo").textContent = t("str_frame_info", { cur: state.strFrame + 1, total: state.strCount });
    $("csStrImg").src = `/api/str/frame?disc=${state.strDisc}&path=${encodeURIComponent(state.strPath)}&frame=${state.strFrame}`;
    const au = $("csStrAudio");
    if (syncAudio && au && au.readyState >= 1 && isFinite(au.duration)) {
      au.currentTime = Math.min(au.duration, state.strFrame / 15.0);
    }
  }
  function stepStrPlay() {
    if (!state.strPlaying || state.strCount <= 0) return;
    const au = $("csStrAudio");
    let next = (state.strFrame + 1) % state.strCount;
    if (au && !au.paused && isFinite(au.currentTime) && au.duration > 0) {
      next = Math.min(state.strCount - 1, Math.floor(au.currentTime * 15.0));
      if (au.ended) { stopStrPlayer(); return; }
    }
    const url = `/api/str/frame?disc=${state.strDisc}&path=${encodeURIComponent(state.strPath)}&frame=${next}`;
    const loader = new Image();
    loader.onload = () => {
      if (!state.strPlaying) return;
      state.strFrame = next;
      $("strScrubber").value = next;
      $("strFrameInfo").textContent = t("str_frame_info", { cur: next + 1, total: state.strCount });
      $("csStrImg").src = url;
      state.strTimer = setTimeout(stepStrPlay, 50);
    };
    loader.onerror = () => { stopStrPlayer(); };
    loader.src = url;
  }
  $("btnStrPlay").onclick = () => {
    const au = $("csStrAudio");
    if (state.strPlaying) {
      stopStrPlayer();
    } else {
      state.strPlaying = true;
      $("btnStrPlay").textContent = t("btn_str_pause");
      if (au && au.src) {
        if (au.readyState >= 1 && isFinite(au.duration)) au.currentTime = Math.min(au.duration, state.strFrame / 15.0);
        au.play().catch(() => {});
      }
      stepStrPlay();
    }
  };
  $("strScrubber").oninput = () => { stopStrPlayer(); showStrFrame(Number($("strScrubber").value), true); };
  $("btnStrPrev10").onclick = () => { stopStrPlayer(); showStrFrame(state.strFrame - 10, true); };
  $("btnStrNext10").onclick = () => { stopStrPlayer(); showStrFrame(state.strFrame + 10, true); };

  async function selectCutscene(idx) {
    stopStrPlayer();
    state.selCutscene = Math.max(0, Math.min(idx, state.cutscenes.length - 1));
    renderCutsceneList();
    const c = state.cutscenes[state.selCutscene]; if (!c) return;
    $("csName").value = c.name||""; $("csPath").value = c.path||""; $("csDisc").value = c.disc||1;
    $("csEvent").value = c.linked_event||""; $("csNotes").value = c.notes||"";
    const wrap = $("csVideoWrap"), vp = $("csVideoPlayer"), strWrap = $("csStrWrap"), au = $("csStrAudio");
    if (c.replacement_file && /\.(mp4|webm)$/i.test(c.replacement_file)) {
      strWrap.classList.add("hidden");
      if (au) { au.pause(); au.removeAttribute("src"); }
      vp.src = `/movies/${encodeURIComponent(c.replacement_file)}`; wrap.classList.remove("hidden");
    } else if (c.path && /\.str$/i.test(c.path) && !c.custom) {
      vp.src = ""; wrap.classList.add("hidden");
      strWrap.classList.remove("hidden");
      $("strFrameInfo").textContent = t("str_scanning");
      const info = await apiGet(`/api/str/info?disc=${c.disc || 1}&path=${encodeURIComponent(c.path)}`);
      if (!info.error && info.frame_count > 0) {
        state.strDisc = c.disc || 1; state.strPath = c.path;
        state.strCount = info.frame_count; state.strFrame = 0;
        $("strScrubber").max = info.frame_count - 1;
        if (au) {
          au.src = `/api/str/audio?disc=${state.strDisc}&path=${encodeURIComponent(state.strPath)}`;
          au.load();
        }
        showStrFrame(0, false);
      } else {
        $("strFrameInfo").textContent = t("str_read_err");
      }
    } else {
      vp.src = ""; wrap.classList.add("hidden"); strWrap.classList.add("hidden");
      if (au) { au.pause(); au.removeAttribute("src"); }
    }
  }
  ["csName","csPath","csDisc","csEvent","csNotes"].forEach((id) => {
    $(id).addEventListener("input", () => {
      const c = state.cutscenes[state.selCutscene]; if (!c) return;
      c.name=$("csName").value; c.path=$("csPath").value; c.disc=Number($("csDisc").value)||1;
      c.linked_event=$("csEvent").value; c.notes=$("csNotes").value; renderCutsceneList();
    });
  });
  $("csFileInput").onchange = async (e) => {
    const f = e.target.files[0]; if (!f) return;
    const buf = await f.arrayBuffer(); let bin = ""; const bytes = new Uint8Array(buf);
    for (let i = 0; i < bytes.length; i += 8192) bin += String.fromCharCode(...bytes.subarray(i, i + 8192));
    const r = await apiPost("/api/upload/movie", { filename: f.name, data_b64: btoa(bin) });
    if (r.ok) { const c = state.cutscenes[state.selCutscene]; if (c) { c.replacement_file = r.filename; selectCutscene(state.selCutscene); } toast(t("toast_video_uploaded", { file: r.filename })); }
  };
  $("btnAddCutscene").onclick = () => { state.cutscenes.push({ id:`cs_${Date.now()}`, name:t("new_cs_name"), path:"MOVIE/CUSTOM.STR", disc:1, custom:true, replacement_file:"", linked_event:"", notes:"" }); selectCutscene(state.cutscenes.length-1); };
  $("btnDelCutscene").onclick = () => { state.cutscenes.splice(state.selCutscene, 1); selectCutscene(0); };
  $("btnSaveCutscenes").onclick = async () => { await apiPost("/api/save/cutscenes", state.cutscenes); toast(t("toast_cs_saved")); };

  // -------------------------------------------------------------------------
  // 7. Archives & Global Save
  // -------------------------------------------------------------------------
  async function loadArchiveFiles() {
    const disc = $("arcDiscSel").value;
    const res = await apiGet(`/api/disc/files?disc=${disc}`);
    const el = $("arcFileList"); el.innerHTML = "";
    (res.files || []).forEach((f) => {
      const d = document.createElement("div"); d.className = "list-item";
      d.innerHTML = `<strong>${f.path}</strong><span class="sub">LBA ${f.lba} · ${(f.size/1024/1024).toFixed(2)} MB</span>`;
      d.onclick = async () => {
        if (!f.path.toUpperCase().endsWith(".STM")) return;
        $("stmBrowserTitle").textContent = t("stm_browser_title_named", { path: f.path, disc });
        const sr = await apiGet(`/api/stm/list?disc=${disc}&stm=${encodeURIComponent(f.path)}`);
        const list = $("stmItemList"); list.innerHTML = "";
        (sr.items || []).forEach((it) => {
          const row = document.createElement("div"); row.className = "mini-card";
          row.innerHTML = `<div class="stm-item-row"><span class="stm-item-name"><strong>${it.name}</strong> <span style="color:var(--muted);">(${Math.round(it.size/1024)} KB)</span></span>
            <a class="btn btn-xs" href="/api/stm/extract?disc=${disc}&stm=${encodeURIComponent(f.path)}&name=${encodeURIComponent(it.name)}">${t("btn_download")}</a></div>`;
          list.appendChild(row);
        });
      };
      el.appendChild(d);
    });
  }
  $("arcDiscSel").onchange = loadArchiveFiles;

  async function saveAll() {
    state.project.name = $("projName").value; state.project.author = $("projAuthor").value;
    state.project.version = $("projVersion").value; state.project.enabled = $("projEnabled").checked; state.project.notes = $("projNotes").value;
    await Promise.all([
      apiPost("/api/save/project", state.project),
      apiPost("/api/save/locations", state.locations),
      apiPost("/api/save/worldmap", state.worldmap),
      apiPost("/api/save/characters", state.characters),
      apiPost("/api/save/items", state.items),
      apiPost("/api/save/quests_events", state.quests),
      apiPost("/api/save/cutscenes", state.cutscenes),
    ]);
    toast(t("toast_all_saved"));
  }
  $("btnSaveAll").onclick = saveAll; $("btnSaveProjectMeta").onclick = saveAll;
  async function launchGame() {
    await saveAll();
    const r = await apiPost("/api/launch_game", {});
    toast(r.ok ? t("toast_game_launched") : t("toast_launch_err", { err: r.error }));
  }
  $("btnLaunchGame").onclick = launchGame; $("btnLaunchGame2").onclick = launchGame;
  $("btnApplyDiscs").onclick = async () => {
    const r = await apiPost("/api/set_discs", { disc1: $("cfgDisc1").value, disc2: $("cfgDisc2").value });
    if (r.ok) {
      if (lastStatus) { lastStatus.discs = r.discs; lastStatus.disc_paths = r.disc_paths; }
      refreshStatusLine();
      toast(t("toast_discs_loaded", { discs: (r.discs || []).join(", ") || t("none") }));
      selectLocation(state.selLoc);
      loadArchiveFiles();
    }
  };

  let lastStatus = null;
  function refreshStatusLine() {
    if (!lastStatus) return;
    $("statusLine").textContent = t("status_line", {
      discs: lastStatus.discs.join(", ") || t("none"),
      count: lastStatus.dialogue_count,
    });
  }

  function refreshDynamicI18n() {
    refreshStatusLine();
    if (locVP) {
      $("btnToggleTex").textContent = locVP.useTex ? t("btn_tex_on") : t("btn_tex_off");
      $("btnToggleNpcSprites").textContent = state.showNpcSprites ? t("btn_npc_sprites_on") : t("btn_npc_sprites_off");
      if (locVP.mesh) {
        $("glHud").textContent = t("hud_3d_full", {
          name: locVP.mesh.name || "TMD",
          tex: locVP.mesh.tex_name ? " + " + locVP.mesh.tex_name : "",
          tris: locVP.mesh.triangles,
        });
      }
      updateLocationMarkers();
    }
    if (wmVP) {
      $("btnWmToggleTex").textContent = wmVP.useTex ? t("btn_tex_on") : t("btn_tex_off");
      $("btnWmTogglePins").textContent = state.wmShowPins ? t("btn_wm_pins_on") : t("btn_wm_pins_off");
      if (wmVP.mesh) {
        $("wmGlHud").textContent = t("hud_3d_full", {
          name: wmVP.mesh.name || "WORLDMAP",
          tex: wmVP.mesh.tex_name ? " + " + wmVP.mesh.tex_name : "",
          tris: wmVP.mesh.triangles,
        });
      }
    }
    renderLocationList();
    if (state.locations[state.selLoc]) renderLocSubLists(state.locations[state.selLoc]);
    if (state.characters[state.selChar]) $("charEditorTitle").textContent = t("char_editor_title_named", { name: state.characters[state.selChar].name });
    renderItemList();
    renderQuestList();
    if (state.quests[state.selQuest]) renderQuestActions(state.quests[state.selQuest]);
    renderCutsceneList();
    if ($("btnStrPlay")) $("btnStrPlay").textContent = state.strPlaying ? t("btn_str_pause") : t("btn_str_play");
    if (state.strCount > 0) $("strFrameInfo").textContent = t("str_frame_info", { cur: state.strFrame + 1, total: state.strCount });
    if (state.dlgItems && state.dlgItems.length) loadDialogues();
  }

  window.onStudioLangChange = refreshDynamicI18n;
  document.querySelectorAll("#langSwitch .lang-btn").forEach((btn) => {
    btn.onclick = () => setLang(btn.dataset.lang);
  });
  applyI18n();

  async function boot() {
    locVP = new Textured3DViewport($("glCanvas"), $("glHud"), $("glLabels"));
    wmVP  = new Textured3DViewport($("wmGlCanvas"), $("wmGlHud"), $("wmGlLabels"));

    const [st, proj] = await Promise.all([apiGet("/api/status"), apiGet("/api/project")]);
    lastStatus = st;
    refreshStatusLine();
    if (st.disc_paths) {
      $("cfgDisc1").value = st.disc_paths["1"] || "";
      $("cfgDisc2").value = st.disc_paths["2"] || "";
    }

    state.project = proj.project || {};
    state.locations = proj.locations || [];
    state.worldmap = proj.worldmap || { pins: [] };
    state.characters = proj.characters || [];
    state.items = proj.items_weapons || [];
    state.quests = proj.quests_events || [];
    state.cutscenes = proj.cutscenes || [];

    $("projName").value = state.project.name || "";
    $("projAuthor").value = state.project.author || "";
    $("projVersion").value = state.project.version || "1.0.0";
    $("projEnabled").checked = state.project.enabled !== false;
    $("projNotes").value = state.project.notes || "";

    selectLocation(1); // Boyzby with full .TEX textures + NPC sprites + Triggers!
    selectPin(0);
    selectChar(0);
    selectItem(0);
    selectQuest(0);
    selectCutscene(0);

    // #10: One-click .tapcmod / .zip Mod Package Export & Import
    if ($("btnExportModPkg")) {
      $("btnExportModPkg").onclick = () => {
        window.location.href = "/api/mod/export_package";
        toast("Exporting .tapcmod package...");
      };
    }
    if ($("btnImportModPkg") && $("modPkgFileInput")) {
      $("btnImportModPkg").onclick = () => $("modPkgFileInput").click();
      $("modPkgFileInput").onchange = async (ev) => {
        const f = ev.target.files[0];
        if (!f) return;
        const arr = new Uint8Array(await f.arrayBuffer());
        let bin = "";
        for (let i = 0; i < arr.length; i++) bin += String.fromCharCode(arr[i]);
        const res = await apiPost("/api/mod/import_package", {
          filename: f.name,
          data_b64: btoa(bin),
        });
        if (res.ok) {
          toast(`Imported ${res.files} files from ${f.name}! Reloading...`);
          setTimeout(() => location.reload(), 900);
        } else {
          toast("Import error: " + (res.error || "unknown"));
        }
      };
    }

    // #11: Dating Simulator Editor Tab
    let datingGirls = [];
    let selGirlIdx = 0;
    async function loadDatingTab() {
      const res = await apiGet("/api/dating/list");
      datingGirls = res.girls || [];
      renderDatingGirlList();
      if (datingGirls.length) selectDatingGirl(selGirlIdx);
    }
    function renderDatingGirlList() {
      const el = $("datingGirlList");
      if (!el) return;
      el.innerHTML = "";
      const lang = (window.getStudioLang && window.getStudioLang()) || "en";
      datingGirls.forEach((g, idx) => {
        const div = document.createElement("div");
        div.className = "list-item" + (idx === selGirlIdx ? " active" : "");
        const nm = lang === "ru" ? g.name_ru : (lang === "uk" ? g.name_uk : g.name);
        div.innerHTML = `<div class="list-item-title">${nm}</div><div class="list-item-sub">${g.stm}</div>`;
        div.onclick = () => selectDatingGirl(idx);
        el.appendChild(div);
      });
    }
    function selectDatingGirl(idx) {
      selGirlIdx = idx;
      renderDatingGirlList();
      const g = datingGirls[idx];
      if (!g) return;
      const lang = (window.getStudioLang && window.getStudioLang()) || "en";
      $("datingGirlTitle").textContent = lang === "ru" ? g.name_ru : (lang === "uk" ? g.name_uk : g.name);
      $("datingGirlStm").textContent = g.stm;
      $("datingPortraitImg").src = g.portrait_url;
      $("datingStartLv").value = (g.custom && g.custom.start_intimacy != null) ? g.custom.start_intimacy : 1;
      $("datingBonus").value = (g.custom && g.custom.date_bonus != null) ? g.custom.date_bonus : 1;
      $("datingNotes").value = (g.custom && g.custom.notes) || "";

      const list = $("datingDialogueList");
      list.innerHTML = "";
      (g.dialogues || []).forEach((d) => {
        const row = document.createElement("div");
        row.className = "mini-item";
        row.style.flexDirection = "column";
        row.style.alignItems = "stretch";
        row.innerHTML = `<div style="font-size:11px;color:var(--muted);">${d.hash} · ${d.module || ""}</div>
          <input class="input-sm" value="${(d.en || "").replace(/"/g, "&quot;")}" style="margin-top:4px;" />`;
        const inp = row.querySelector("input");
        inp.onchange = async () => {
          d.en = inp.value;
          await apiPost("/api/save/dialogue", d);
          toast("Saved date line " + d.hash);
        };
        list.appendChild(row);
      });
    }
    if ($("btnSaveDating")) {
      $("btnSaveDating").onclick = async () => {
        const g = datingGirls[selGirlIdx];
        if (!g) return;
        g.custom = {
          start_intimacy: parseInt($("datingStartLv").value, 10) || 1,
          date_bonus: parseInt($("datingBonus").value, 10) || 1,
          notes: $("datingNotes").value || "",
        };
        const payload = {};
        datingGirls.forEach((x) => { payload[x.id] = x.custom || {}; });
        await apiPost("/api/save/dating", payload);
        toast("Saved Dating Simulator config!");
      };
    }
    const datingTabBtn = document.querySelector('.tab[data-tab="dating"]');
    if (datingTabBtn) {
      datingTabBtn.addEventListener("click", () => {
        if (!datingGirls.length) loadDatingTab();
      });
    }
  }
  boot();
})();
