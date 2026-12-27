#pragma once

// Tableau de bord HTML local de EPZminer (servi sur http://127.0.0.1:<port>/).
// Page autonome (aucune ressource externe) : elle interroge /1/summary toutes
// les 2 secondes et affiche l'etat des pools, les tours EPIC/Zecnero, le debit et
// les partages par piece.
static const char kDashboardHtml[] = R"FPDASH(<!doctype html>
<html lang="fr">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>EPZminer — tableau de bord</title>
<style>
  :root {
    --bg: #0d1117; --card: #161b22; --line: #262d38; --txt: #e6edf3; --mut: #8b949e;
    --ok: #3fb950; --warn: #d29922; --err: #f85149; --acc: #58a6ff; --epic: #a371f7; --zmr: #2dd4bf;
  }
  * { box-sizing: border-box; }
  body { margin: 0; background: var(--bg); color: var(--txt);
         font: 14px/1.45 system-ui, -apple-system, "Segoe UI", Roboto, sans-serif; }
  header { display: flex; flex-wrap: wrap; gap: 8px 20px; align-items: center; justify-content: space-between;
           padding: 14px 22px; border-bottom: 1px solid var(--line); background: #0b0f14; }
  .brand { font-size: 18px; display: flex; align-items: center; gap: 8px; }
  .brand .logo { color: var(--acc); }
  .meta { color: var(--mut); font-size: 12.5px; display: flex; align-items: center; gap: 8px; flex-wrap: wrap; }
  .dot { width: 9px; height: 9px; border-radius: 50%; background: var(--mut); display: inline-block; }
  .dot.ok { background: var(--ok); box-shadow: 0 0 8px var(--ok); } .dot.err { background: var(--err); }
  main { padding: 18px 22px 30px; max-width: 1280px; margin: 0 auto; display: grid; gap: 16px; }
  .cards { display: grid; grid-template-columns: repeat(auto-fit, minmax(220px, 1fr)); gap: 14px; }
  .card, .panel { background: var(--card); border: 1px solid var(--line); border-radius: 10px; padding: 14px 16px; }
  .label { color: var(--mut); font-size: 12px; text-transform: uppercase; letter-spacing: .06em; }
  .value { font-size: 30px; font-weight: 650; margin-top: 4px; font-variant-numeric: tabular-nums; }
  .value.mid { font-size: 22px; }
  .sub { color: var(--mut); font-size: 12.5px; margin-top: 4px; }
  .sub b { color: var(--txt); font-weight: 600; }
  .grid2 { display: grid; grid-template-columns: repeat(auto-fit, minmax(330px, 1fr)); gap: 16px; }
  h2 { font-size: 13px; text-transform: uppercase; letter-spacing: .07em; color: var(--mut);
       margin: 0 0 10px; font-weight: 600; }
  table { width: 100%; border-collapse: collapse; font-variant-numeric: tabular-nums; }
  th, td { text-align: left; padding: 7px 6px; border-bottom: 1px solid var(--line); font-size: 13.5px; }
  th { color: var(--mut); font-weight: 500; font-size: 12px; }
  tr:last-child td { border-bottom: 0; }
  td.num, th.num { text-align: right; }
  .pill { display: inline-block; padding: 2px 9px; border-radius: 999px; font-size: 12px; font-weight: 600; }
  .pill.epic { background: rgba(163,113,247,.16); color: #c9a8ff; }
  .pill.zmr { background: rgba(45,212,191,.16); color: #7ee8da; }
  .pill.off { background: rgba(139,148,158,.16); color: var(--mut); }
  .pill.ok { background: rgba(63,185,80,.15); color: var(--ok); }
  .pill.ko { background: rgba(248,81,73,.15); color: var(--err); }
  .pill.warn { background: rgba(210,153,34,.15); color: var(--warn); }
  .bar { height: 14px; border-radius: 7px; background: #0b0f14; overflow: hidden; display: flex; margin: 8px 0 6px; }
  .bar > span { display: block; height: 100%; }
  .bar .epic { background: linear-gradient(90deg, #8a63e8, #a371f7); }
  .bar .zmr { background: linear-gradient(90deg, #149e90, #2dd4bf); }
  .legend { display: flex; justify-content: space-between; color: var(--mut); font-size: 12.5px; flex-wrap: wrap; gap: 4px 14px; }
  .legend b { color: var(--txt); }
  .kv { display: grid; grid-template-columns: 118px 1fr; gap: 5px 10px; font-size: 13.5px; }
  .kv .k { color: var(--mut); }
  .mono { font-family: ui-monospace, SFMono-Regular, Menlo, Consolas, monospace; font-size: 12.5px; }
  .pool-head { display: flex; align-items: center; justify-content: space-between; margin-bottom: 8px; gap: 10px; }
  .pool-name { font-weight: 650; display: flex; align-items: center; gap: 8px; }
  .errline { color: var(--warn); font-size: 12.5px; margin-top: 8px; word-break: break-word; }
  footer { color: var(--mut); font-size: 12px; text-align: center; padding: 4px 0 0; }
</style>
</head>
<body>
<header>
  <div class="brand"><span class="logo">&#9935;</span><strong>EPZminer</strong> <span id="ver" class="sub"></span></div>
  <div class="meta"><span id="host"></span><span id="uptime"></span><span>maj <span id="ts">—</span></span><span id="dot" class="dot"></span></div>
</header>
<main>
  <section class="cards">
    <div class="card">
      <div class="label">Débit 10 s</div>
      <div class="value" id="hr10">—</div>
      <div class="sub">60 s <b id="hr60">—</b> · 15 min <b id="hr900">—</b> · max <b id="hrmax">—</b></div>
    </div>
    <div class="card">
      <div class="label">Pièce active</div>
      <div class="value mid" id="activeCoin">—</div>
      <div class="sub" id="activeSub">—</div>
    </div>
    <div class="card">
      <div class="label">Job actif</div>
      <div class="value mid" id="jobHeight">—</div>
      <div class="sub">difficulté <b id="jobDiff">—</b> · <span id="jobPool">—</span> · il y a <b id="jobAge">—</b></div>
    </div>
    <div class="card">
      <div class="label">Partages</div>
      <div class="value mid" id="shareGood">—</div>
      <div class="sub">acceptés sur <b id="shareTotal">—</b> · rejetés <b id="shareBad">—</b> · latence <b id="lastLat">—</b></div>
    </div>
  </section>

  <div class="grid2">
    <section class="panel">
      <h2>Tours EPIC / ZECNERO (session)</h2>
      <div class="bar"><span class="epic" id="barEpic" style="width:0%"></span><span class="zmr" id="barZmr" style="width:0%"></span></div>
      <div class="legend">
        <span><span class="pill epic">EPIC rx/epic</span> <b id="tEpic">—</b> (<span id="pEpic">—</span>)</span>
        <span><span class="pill zmr">ZMR rx/zecnero2</span> <b id="tZmr">—</b> (<span id="pZmr">—</span>)</span>
      </div>
      <div class="sub" style="margin-top:10px">Bascules depuis le démarrage : <b id="switches">—</b> · dernière : <b id="lastSwitch">—</b> · minage actif depuis <b id="segAge">—</b></div>
    </section>

    <section class="panel">
      <h2>Partages par pièce</h2>
      <table>
        <thead><tr><th>Pièce</th><th class="num">Acceptés</th><th class="num">Rejetés</th><th class="num">Total</th></tr></thead>
        <tbody>
          <tr><td><span class="pill epic">EPIC</span></td><td class="num" id="sEpicOk">—</td><td class="num" id="sEpicKo">—</td><td class="num" id="sEpicTot">—</td></tr>
          <tr><td><span class="pill zmr">ZMR</span></td><td class="num" id="sZmrOk">—</td><td class="num" id="sZmrKo">—</td><td class="num" id="sZmrTot">—</td></tr>
          <tr><td><b>Total</b></td><td class="num"><b id="sAllOk">—</b></td><td class="num"><b id="sAllKo">—</b></td><td class="num"><b id="sAllTot">—</b></td></tr>
        </tbody>
      </table>
      <div class="errline" id="errLine" style="display:none"></div>
    </section>
  </div>

  <div class="grid2">
    <section class="panel">
      <div class="pool-head"><div class="pool-name"><span class="pill epic">EPIC</span> <span id="epPool">—</span></div><span id="epState" class="pill off">—</span></div>
      <div class="kv">
        <span class="k">Algorithme</span><span>rx/epic (RandomX Epic Cash)</span>
        <span class="k">Bloc courant</span><span id="epBlock">—</span>
        <span class="k">Hauteur / diff</span><span id="epHd">—</span>
        <span class="k">Dataset RandomX</span><span id="epDs">—</span>
        <span class="k">Hugepages</span><span id="epHp">—</span>
        <span class="k">Graine (époque)</span><span class="mono" id="epSeed">—</span>
      </div>
    </section>
    <section class="panel">
      <div class="pool-head"><div class="pool-name"><span class="pill zmr">ZMR</span> <span id="xmPool">—</span></div><span id="xmState" class="pill off">—</span></div>
      <div class="kv">
        <span class="k">Algorithme</span><span>rx/zecnero2 (RandomX v2 + sel Zecnero)</span>
        <span class="k">Rôle</span><span>Repli pendant les blocs EPIC non-RandomX (ProgPoW/Cuckoo)</span>
        <span class="k">Hauteur / diff</span><span id="xmHd">—</span>
        <span class="k">Dataset RandomX</span><span id="xmDs">—</span>
        <span class="k">Hugepages</span><span id="xmHp">—</span>
        <span class="k">Graine (époque)</span><span class="mono" id="xmSeed">—</span>
      </div>
    </section>
  </div>

  <section class="panel">
    <h2>Système</h2>
    <div class="kv" style="grid-template-columns:150px 1fr;">
      <span class="k">Processeur</span><span id="cpuBrand">—</span>
      <span class="k">Threads / mode</span><span id="sysThreads">—</span>
      <span class="k">Hugepages</span><span id="sysHp">—</span>
      <span class="k">Réglage MSR</span><span id="sysMsr">—</span>
      <span class="k">Frais de développement</span><span id="sysDonate">—</span>
      <span class="k">Hachages calculés</span><span id="sysHashes">—</span>
    </div>
  </section>
  <footer id="foot">EPZminer — page locale, écoute uniquement sur 127.0.0.1</footer>
</main>
<script>
(function () {
  "use strict";
  var $ = function (id) { return document.getElementById(id); };
  var last = null;

  function fmtHs(v) {
    if (v == null || isNaN(v)) return "—";
    if (v >= 1e9) return (v / 1e9).toFixed(2).replace(".", ",") + " GH/s";
    if (v >= 1e6) return (v / 1e6).toFixed(2).replace(".", ",") + " MH/s";
    if (v >= 1e3) return (v / 1e3).toFixed(2).replace(".", ",") + " kH/s";
    return v.toFixed(1).replace(".", ",") + " H/s";
  }
  function fmtDiff(v) {
    if (v == null || isNaN(v) || v <= 0) return "—";
    if (v >= 1e9) return (v / 1e9).toFixed(2).replace(".", ",") + " G";
    if (v >= 1e6) return (v / 1e6).toFixed(2).replace(".", ",") + " M";
    if (v >= 1e3) return (v / 1e3).toFixed(1).replace(".", ",") + " K";
    return String(Math.round(v));
  }
  function fmtDur(ms) {
    if (ms == null || ms < 0) return "—";
    var s = Math.floor(ms / 1000);
    if (s < 60) return s + " s";
    var m = Math.floor(s / 60), h = Math.floor(m / 60), d = Math.floor(h / 24);
    if (d > 0) return d + " j " + (h % 24) + " h";
    if (h > 0) return h + " h " + String(m % 60).padStart(2, "0") + " min";
    return m + " min " + String(s % 60).padStart(2, "0") + " s";
  }
  function fmtInt(v) {
    if (v == null || isNaN(v)) return "—";
    return Math.round(v).toString().replace(/\B(?=(\d{3})+(?!\d))/g, " ");
  }
  function shortSeed(s) { return s ? s.slice(0, 16) + "…" : "—"; }
  function setPill(el, text, cls) { el.textContent = text; el.className = "pill " + cls; }
  function dsText(p) {
    if (!p) return "—";
    if (!p.configured) return "non configuré";
    if (p.initializing) return "initialisation…";
    if (!p.dataset_ready) return "en attente de graine";
    return p.dataset_mode === "full" ? "prêt (complet)" : "prêt (mode lent)";
  }

  function render(j) {
    var hr = j.hashrate || {}, tot = hr.total || [0, 0, 0];
    $("ver").textContent = "v" + (j.version || "?");
    $("host").textContent = j.id || "";
    $("uptime").textContent = "· en ligne depuis " + fmtDur((j.connection && j.connection.uptime ? j.connection.uptime : 0) * 1000);
    $("hr10").textContent = fmtHs(tot[0]);
    $("hr60").textContent = fmtHs(tot[1]);
    $("hr900").textContent = fmtHs(tot[2]);
    $("hrmax").textContent = fmtHs(hr.highest || 0);

    var epz = j.epzminer || {}, act = epz.active || {}, st = epz.stats || {}, turns = epz.turns || {}, dn = epz.donate || {};
    var src = act.source || "aucun";
    var badge = $("activeCoin");
    if (dn.active || act.dev) {
      badge.textContent = "FRAIS DEV · " + (src === "aucun" ? "?" : src);
      badge.style.color = "#ffcf6b";
    }
    else if (src === "EPIC") { badge.textContent = "EPIC · rx/epic"; badge.style.color = "#c9a8ff"; }
    else if (src === "ZMR") { badge.textContent = "ZMR · rx/zecnero2 (repli)"; badge.style.color = "#7ee8da"; }
    else { badge.textContent = "arrêt du minage"; badge.style.color = "#8b949e"; }
    $("activeSub").textContent = (act.pool || "—") + (act.algo ? " · " + act.algo : "") + ((dn.active || act.dev) ? " · fenêtre de frais en cours" : "");

    $("jobHeight").textContent = act.height ? fmtInt(act.height) : "—";
    $("jobDiff").textContent = fmtDiff(act.diff);
    $("jobPool").textContent = act.pool || "—";
    $("jobAge").textContent = act.source ? fmtDur(act.age_ms) : "—";

    var res = j.results || {};
    var ok = res.shares_good || 0, tt = res.shares_total || 0, ko = Math.max(0, tt - ok);
    $("shareGood").textContent = fmtInt(ok);
    $("shareTotal").textContent = fmtInt(tt);
    $("shareBad").textContent = fmtInt(ko);
    $("lastLat").textContent = (j.connection && j.connection.ping != null) ? fmtInt(j.connection.ping) + " ms" : "—";

    var ep = st.epic || {}, xm = st.zmr || {};
    var eok = ep.accepted || 0, eko = ep.rejected || 0, xok = xm.accepted || 0, xko = xm.rejected || 0;
    $("sEpicOk").textContent = fmtInt(eok); $("sEpicKo").textContent = fmtInt(eko); $("sEpicTot").textContent = fmtInt(eok + eko);
    $("sZmrOk").textContent = fmtInt(xok); $("sZmrKo").textContent = fmtInt(xko); $("sZmrTot").textContent = fmtInt(xok + xko);
    $("sAllOk").textContent = fmtInt(eok + xok); $("sAllKo").textContent = fmtInt(eko + xko); $("sAllTot").textContent = fmtInt(eok + eko + xok + xko);
    var errs = res.error_log || [];
    if (errs.length) { $("errLine").style.display = ""; $("errLine").textContent = "Dernière erreur : " + errs[errs.length - 1]; }
    else { $("errLine").style.display = "none"; }

    var ems = turns.epic_ms || 0, xms = turns.zmr_ms || 0, sum = ems + xms;
    var pe = sum > 0 ? (100 * ems / sum) : 0, px = sum > 0 ? (100 * xms / sum) : 0;
    $("barEpic").style.width = pe.toFixed(1) + "%";
    $("barZmr").style.width = px.toFixed(1) + "%";
    $("tEpic").textContent = fmtDur(ems); $("pEpic").textContent = pe.toFixed(0) + " %";
    $("tZmr").textContent = fmtDur(xms); $("pZmr").textContent = px.toFixed(0) + " %";
    $("switches").textContent = fmtInt(turns.switches || 0);
    $("lastSwitch").textContent = turns.switch_count_never ? "—" : ((act.source && turns.last_switch_age_ms != null) ? "il y a " + fmtDur(turns.last_switch_age_ms) : "—");
    $("segAge").textContent = act.source ? fmtDur(act.age_ms) : "—";

    var epic = epz.epic || {}, zmr = epz.zmr || {};
    $("epPool").textContent = epic.pool || "—";
    setPill($("epState"), epic.connected ? "connecté" : "déconnecté", epic.connected ? "ok" : "ko");
    if (epic.connected) {
      var rx = epic.randomx;
      $("epBlock").innerHTML = "";
      var span = document.createElement("span");
      span.className = "pill " + (rx ? "epic" : "warn");
      span.textContent = rx ? "bloc RandomX en cours" : "bloc non-RandomX (" + (epic.algo && epic.algo !== "randomx" ? epic.algo : "progpow/cuckoo") + ")";
      $("epBlock").appendChild(span);
    } else { $("epBlock").textContent = "—"; }
    $("epHd").textContent = (epic.height ? fmtInt(epic.height) : "—") + " / " + fmtDiff(epic.diff);
    $("epDs").textContent = dsText(epic);
    $("epHp").textContent = epic.configured ? (epic.hugepages ? "oui (100 %)" : "non (pages classiques)") : "—";
    $("epSeed").textContent = shortSeed(epic.seed);

    $("xmPool").textContent = zmr.pool || "—";
    setPill($("xmState"), zmr.connected ? "connecté" : "déconnecté", zmr.connected ? "ok" : "ko");
    $("xmHd").textContent = (zmr.height ? fmtInt(zmr.height) : "—") + " / " + fmtDiff(zmr.diff);
    $("xmDs").textContent = dsText(zmr);
    $("xmHp").textContent = zmr.configured ? (zmr.hugepages ? "oui (100 %)" : "non (pages classiques)") : "—";
    $("xmSeed").textContent = shortSeed(zmr.seed);

    $("cpuBrand").textContent = (j.cpu && j.cpu.brand) || "—";
    $("sysThreads").textContent = (epz.threads || (j.cpu && j.cpu.threads) || "—") + " threads" +
      (epz.threads_recommended ? " (recommandé " + epz.threads_recommended + ")" : "") + " · mode " + (j.mode || "—");
    $("sysHp").textContent = "EPIC " + (epic.hugepages ? "oui" : "non") + " · ZMR " + (zmr.hugepages ? "oui" : "non") +
      " · scratchpads 2 Mo (THP)";
    var msr = epz.msr || {};
    $("sysMsr").textContent = msr.applied ? ("oui · " + (msr.preset || "?")) : (msr.preset === "desactive" ? "désactivé" : "non (" + (msr.preset || "aucun") + ")");
    var dtext = (dn.level != null ? dn.level : 1) + " % du temps de minage";
    if (dn.active) dtext += " · fenêtre en cours (" + (dn.source || "?") + ")";
    dtext += " · déjà payé " + fmtDur(dn.paid_ms || 0) + " · partages " + fmtInt(dn.accepted || 0) + " accepté(s)";
    if (dn.rejected) dtext += " / " + fmtInt(dn.rejected) + " rejeté(s)";
    dtext += " · dette restante " + fmtDur(dn.debt_ms || 0);
    $("sysDonate").textContent = dtext;
    $("sysHashes").textContent = fmtInt(res.hashes_total || 0);
    last = j;
  }

  function poll() {
    fetch("/1/summary", { cache: "no-store" })
      .then(function (r) { if (!r.ok) throw new Error("HTTP " + r.status); return r.json(); })
      .then(function (j) {
        $("dot").className = "dot ok";
        $("ts").textContent = new Date().toLocaleTimeString("fr-FR");
        render(j);
      })
      .catch(function (e) {
        $("dot").className = "dot err";
        $("ts").textContent = "hors ligne (" + e.message + ")";
      });
  }
  poll();
  setInterval(poll, 2000);
})();
</script>
</body>
</html>
)FPDASH";
