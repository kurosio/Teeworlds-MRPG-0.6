#!/usr/bin/env node
// Starts the whole bridge stack of web-tools/tools on Linux, macOS and Windows:
//   skins_api             FastAPI, renders the Teeworlds skins used as Discord avatars
//   web translate editor  Node.js, edits the server_lang files
//   discord bridge        Python, chat and announcements between the game servers and Discord
//
//   node run_bridge_stack.mjs            install what is missing, start everything, wait for the bridge
//   node run_bridge_stack.mjs stop       stop services that are still running from an earlier start
//   node run_bridge_stack.mjs status     show which services are running
//   Ctrl+C stops the three services again.
//
// run_bridge_stack.bat is a thin wrapper around this file.
//
// Settings (environment variables, defaults in brackets):
//   BRIDGE_HOST [192.124.189.87]        address skins_api binds to; when the default does not
//                                       belong to this machine it falls back to 127.0.0.1
//   BRIDGE_PORT [8000]                  port of skins_api
//   BRIDGE_HEALTH_HOST [BRIDGE_HOST]    address of the health checks (0.0.0.0 -> 127.0.0.1)
//   BRIDGE_PUBLIC_HOST                  address printed for remote access
//   WEB_EDITOR_TRANSLATE_HOST [0.0.0.0] / WEB_EDITOR_TRANSLATE_PORT [3001]
//   WEB_EDITOR_TRANSLATE_HEALTH_HOST [127.0.0.1]
//   WEB_EDITOR_TRANSLATE_WAIT [300]     seconds the editor may take (npm install + build on first start)
//   TRANSLATION_ROOT [/root/mmorpg/server_lang, otherwise <repo>/server_lang]
//   SKIP_INSTALL [0]                    1 = do not run pip install
//   VENV_DIR [<tools>/.venv]            RUN_DIR [<tools>/.run]
//   SKINS_LOG_FILE / DISCORD_LOG_FILE / WEB_EDITOR_TRANSLATE_LOG_FILE
//   DISCORD_BRIDGE_CONFIG               config of the discord bridge (default: discord/bridge.cfg)

import { spawn, spawnSync } from 'node:child_process';
import fs from 'node:fs';
import http from 'node:http';
import https from 'node:https';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { env, firstLanAddress, isAlive, probePort, readCmdline, readPidFile, readTail, sleep } from './lib/launcher-utils.mjs';

const IS_WINDOWS = process.platform === 'win32';
const ROOT_DIR = path.dirname(fileURLToPath(import.meta.url));
const SKINS_DIR = path.join(ROOT_DIR, 'skins_api');
const DISCORD_DIR = path.join(ROOT_DIR, 'discord');
const WEB_EDITOR_DIR = path.join(ROOT_DIR, 'web-translate-editor');
const WEB_EDITOR_CONTROL = path.join(WEB_EDITOR_DIR, 'web-editor-control.mjs');
const BRIDGE_SCRIPT = path.join(DISCORD_DIR, 'main.py');
const PROD_TRANSLATION_ROOT = '/root/mmorpg/server_lang';
const REPO_TRANSLATION_ROOT = path.resolve(ROOT_DIR, '..', '..', 'server_lang');

// Runs while the settings are read, before main(): print the problem and leave right away.
function parsePort(value, name) {
  const port = Number(value);
  if (!Number.isInteger(port) || port < 1 || port > 65535) {
    console.error(`[bridge] ERROR: ${name} must be a number between 1 and 65535 (got "${value}")`);
    process.exit(1);
  }
  return port;
}

const IS_START_COMMAND = !process.argv[2] || process.argv[2] === 'start';
const DEFAULT_BRIDGE_HOST = '192.124.189.87'; // public address of the production server
const HOST = resolveBindHost(env('BRIDGE_HOST', DEFAULT_BRIDGE_HOST));
const PORT = parsePort(env('BRIDGE_PORT', '8000'), 'BRIDGE_PORT');
const HEALTH_HOST = normalizeHealthHost(env('BRIDGE_HEALTH_HOST', HOST));
const WEB_EDITOR_HOST = env('WEB_EDITOR_TRANSLATE_HOST', '0.0.0.0');
let webEditorPort = parsePort(env('WEB_EDITOR_TRANSLATE_PORT', '3001'), 'WEB_EDITOR_TRANSLATE_PORT');
const WEB_EDITOR_HEALTH_HOST = normalizeHealthHost(env('WEB_EDITOR_TRANSLATE_HEALTH_HOST', '127.0.0.1'));
const WEB_EDITOR_WAIT = Math.max(1, Number(env('WEB_EDITOR_TRANSLATE_WAIT', '300')) || 300);
const TRANSLATION_ROOT = path.resolve(
  env('TRANSLATION_ROOT', fs.existsSync(PROD_TRANSLATION_ROOT) ? PROD_TRANSLATION_ROOT : REPO_TRANSLATION_ROOT)
);
const SKIP_INSTALL = env('SKIP_INSTALL', '0');

const VENV_DIR = path.resolve(env('VENV_DIR', path.join(ROOT_DIR, '.venv')));
const VENV_PYTHON = IS_WINDOWS
  ? path.join(VENV_DIR, 'Scripts', 'python.exe')
  : path.join(VENV_DIR, 'bin', 'python');
const RUN_DIR = path.resolve(env('RUN_DIR', path.join(ROOT_DIR, '.run')));
const SKINS_PID_FILE = path.join(RUN_DIR, 'skins_api.pid');
const DISCORD_PID_FILE = path.join(RUN_DIR, 'discord_bridge.pid');
const LAUNCHER_PID_FILE = path.join(RUN_DIR, 'launcher.pid');
const STOP_REQUEST_FILE = path.join(RUN_DIR, 'stop.request');
const SKINS_LOG_FILE = path.resolve(env('SKINS_LOG_FILE', path.join(ROOT_DIR, 'skins_api.log')));
const DISCORD_LOG_FILE = path.resolve(env('DISCORD_LOG_FILE', path.join(ROOT_DIR, 'discord_bridge.log')));
const WEB_EDITOR_LOG_FILE = path.resolve(env('WEB_EDITOR_TRANSLATE_LOG_FILE', path.join(ROOT_DIR, 'web_translate_editor.log')));
const WEB_EDITOR_SERVER_LOG = path.resolve(env('WEB_EDITOR_TRANSLATE_SERVER_LOG', path.join(WEB_EDITOR_DIR, 'web-editor.log')));
const WEB_EDITOR_PID_FILE = path.join(WEB_EDITOR_DIR, '.web-editor.pid');

let signalExitCode = null;
let stopRequested = false;
let editorChild = null; // the editor launcher while it installs/builds, see startServices()

// --- helpers ----------------------------------------------------------------------------

function log(message) {
  console.log(`[bridge] ${message}`);
}

function fail(message) {
  throw new Error(message);
}

function normalizeHealthHost(host) {
  return host === '0.0.0.0' || host === '::' || host === '[::]' ? '127.0.0.1' : host;
}

function urlHost(host) {
  return host.includes(':') && !host.startsWith('[') ? `[${host}]` : host;
}

function isWildcard(host) {
  return host === '0.0.0.0' || host === '::' || host === '[::]' || host === '*';
}

function localAddresses() {
  const addresses = new Set(['127.0.0.1', '::1']);
  for (const list of Object.values(os.networkInterfaces())) {
    for (const address of list || []) {
      addresses.add(address.address);
    }
  }
  return addresses;
}

// The default bind address is the public IP of the production server. It cannot be bound anywhere
// else, so on other machines skins_api falls back to 127.0.0.1 unless BRIDGE_HOST says otherwise.
function resolveBindHost(host) {
  if (process.env.BRIDGE_HOST || isWildcard(host) || localAddresses().has(host)) {
    return host;
  }
  if (IS_START_COMMAND) {
    log(`BRIDGE_HOST is not set and the default ${host} does not belong to this machine: skins_api binds to 127.0.0.1.`);
    log('Set BRIDGE_HOST=0.0.0.0 to make skins_api reachable from the network.');
  }
  return '127.0.0.1';
}

function publicHost() {
  const configured = env('BRIDGE_PUBLIC_HOST', '');
  if (configured) {
    return configured;
  }
  if (!isWildcard(HOST) && HOST !== '127.0.0.1' && HOST !== '::1') {
    return HOST;
  }
  return firstLanAddress() || '127.0.0.1';
}

function writePidFile(file, pid) {
  fs.mkdirSync(path.dirname(file), { recursive: true });
  fs.writeFileSync(file, `${pid}\n`);
}

// The pid files can outlive their process and the pid can be reused: on Linux make sure that the
// process still is the expected one before signalling it. Where /proc does not exist this cannot
// be checked, so the pid is trusted.
function cmdlineMatches(pid, marker) {
  if (!marker || IS_WINDOWS || !fs.existsSync('/proc')) {
    return true;
  }
  const cmdline = readCmdline(pid);
  return cmdline === null || cmdline.includes(marker);
}

function isPythonCmdline(cmdline) {
  const first = cmdline.trim().split(/\s+/)[0] || '';
  return /(^|[/\\])python[\d.]*$/.test(first);
}

// Finds services that were started outside the pid files (Linux only): Python processes whose
// command line contains the marker. A script started with a relative path ("python main.py") is
// recognised by its working directory. Editors and greps that merely mention the file are not
// Python processes and are never matched.
function findPythonProcesses(marker, cwd = '') {
  if (IS_WINDOWS || !fs.existsSync('/proc')) {
    return [];
  }
  const pids = [];
  let entries = [];
  try {
    entries = fs.readdirSync('/proc');
  } catch {
    return [];
  }
  for (const entry of entries) {
    if (!/^\d+$/.test(entry)) {
      continue;
    }
    const pid = Number(entry);
    if (pid === process.pid) {
      continue;
    }
    const cmdline = readCmdline(pid);
    if (cmdline === null || !isPythonCmdline(cmdline)) {
      continue;
    }
    if (cmdline.includes(marker)) {
      pids.push(pid);
      continue;
    }
    if (cwd && cmdline.includes(path.basename(marker))) {
      try {
        if (fs.realpathSync(`/proc/${pid}/cwd`) === fs.realpathSync(cwd)) {
          pids.push(pid);
        }
      } catch {
        // the process ended in the meantime
      }
    }
  }
  return pids;
}

function httpOk(url, timeoutMs = 2000) {
  return new Promise((resolve) => {
    const client = url.startsWith('https:') ? https : http;
    let settled = false;
    const done = (ok) => {
      if (!settled) {
        settled = true;
        resolve(ok);
      }
    };
    const request = client.get(url, { timeout: timeoutMs }, (response) => {
      response.resume();
      done(response.statusCode >= 200 && response.statusCode < 400);
    });
    request.on('timeout', () => {
      request.destroy();
      done(false);
    });
    request.on('error', () => done(false));
  });
}

async function waitForHttp(url, seconds) {
  for (let i = 0; i < seconds; i += 1) {
    if (await httpOk(url)) {
      return true;
    }
    await sleep(1000);
  }
  return false;
}

function showLog(file) {
  const tail = readTail(file);
  if (!tail) {
    return;
  }
  const lines = tail.split('\n');
  if (lines.length > 0 && lines[lines.length - 1] === '') {
    lines.pop();
  }
  console.log(`[bridge] ---- ${file} (last 80 lines) ----`);
  console.log(lines.slice(-80).join('\n'));
  console.log(`[bridge] ---- end of ${file} ----`);
}

async function waitForService(name, url, logFile, seconds, child) {
  for (let i = 0; i < seconds; i += 1) {
    if (await httpOk(url)) {
      return true;
    }
    if (child.exited || !isAlive(child.pid)) {
      log(`${name} is not running any more.`);
      showLog(logFile);
      return false;
    }
    await sleep(1000);
  }
  log(`${name} did not become ready in time: ${url}`);
  showLog(logFile);
  return false;
}

function canConnect(host, port, timeoutMs = 2000) {
  return new Promise((resolve) => {
    const socket = net.connect({ host, port });
    let settled = false;
    const done = (ok) => {
      if (!settled) {
        settled = true;
        socket.destroy();
        resolve(ok);
      }
    };
    socket.setTimeout(timeoutMs);
    socket.once('connect', () => done(true));
    socket.once('timeout', () => done(false));
    socket.once('error', () => done(false));
  });
}

// Verifies that the editor really listens where it was asked to: answering on 127.0.0.1 is not
// enough when it has to be reachable from the network.
async function checkNetworkBind(name, port, requiredHost) {
  const target = isWildcard(requiredHost) ? firstLanAddress() : requiredHost;
  if (!target) {
    log(`no external network address found: the bind address of ${name} is not checked.`);
    return;
  }
  if (await canConnect(target, port)) {
    return;
  }
  if (isWildcard(requiredHost) && (await canConnect('127.0.0.1', port))) {
    fail(`${name} answers on 127.0.0.1:${port} but not on ${target}:${port}: it is not bound to ${requiredHost}, so it cannot be opened from the network.`);
  }
  fail(`${name} is not reachable on ${target}:${port}.`);
}

function waitExit(child, timeoutMs = 0) {
  return new Promise((resolve) => {
    let settled = false;
    let timer = null;
    const finish = (result) => {
      if (settled) {
        return;
      }
      settled = true;
      if (timer) {
        clearTimeout(timer);
      }
      resolve(result);
    };
    child.once('exit', (code, signal) => finish({ code, signal, timedOut: false }));
    child.once('error', (error) => finish({ code: 1, signal: null, timedOut: false, error }));
    if (child.exitCode !== null || child.signalCode !== null) {
      finish({ code: child.exitCode, signal: child.signalCode, timedOut: false });
    }
    if (timeoutMs > 0) {
      timer = setTimeout(() => {
        killTree(child);
        finish({ code: null, signal: null, timedOut: true });
      }, timeoutMs);
    }
  });
}

// Stops a child together with everything it started (npm runs through a shell and node).
function killTree(child) {
  if (!child || !child.pid) {
    return;
  }
  if (IS_WINDOWS) {
    spawnSync('taskkill', ['/PID', String(child.pid), '/T', '/F'], { stdio: 'ignore', windowsHide: true });
    return;
  }
  try {
    process.kill(-child.pid, 'SIGKILL'); // negative pid = the process group of the detached child
  } catch {
    try {
      child.kill('SIGKILL');
    } catch {
      // already gone
    }
  }
}

function spawnService(command, args, cwd, logFile) {
  fs.mkdirSync(path.dirname(logFile), { recursive: true });
  const fd = fs.openSync(logFile, 'a');
  let child;
  try {
    child = spawn(command, args, {
      cwd,
      env: process.env,
      detached: true, // own process group: Ctrl+C in this console does not reach the service
      windowsHide: true,
      stdio: ['ignore', fd, fd],
    });
  } finally {
    fs.closeSync(fd);
  }
  child.exited = false;
  child.on('exit', () => {
    child.exited = true;
  });
  child.on('error', (error) => {
    child.exited = true;
    child.spawnError = error;
  });
  return child;
}

function findSystemPython() {
  const candidates = IS_WINDOWS
    ? [{ command: 'py', args: ['-3'] }, { command: 'python', args: [] }, { command: 'python3', args: [] }]
    : [{ command: 'python3', args: [] }, { command: 'python', args: [] }];
  for (const candidate of candidates) {
    const result = spawnSync(
      candidate.command,
      [...candidate.args, '-c', 'import sys; raise SystemExit(0 if sys.version_info >= (3, 8) else 1)'],
      { stdio: 'ignore', windowsHide: true }
    );
    if (!result.error && result.status === 0) {
      return candidate;
    }
  }
  return null;
}

function runPython(python, args, options = {}) {
  return spawnSync(python, args, { stdio: 'inherit', windowsHide: true, ...options });
}

// --- stopping ---------------------------------------------------------------------------

async function terminate(pid) {
  if (IS_WINDOWS) {
    spawnSync('taskkill', ['/PID', String(pid), '/T', '/F'], { stdio: 'ignore', windowsHide: true });
    return;
  }

  try {
    process.kill(pid, 'SIGTERM');
  } catch {
    return;
  }

  const deadline = Date.now() + 20000;
  while (isAlive(pid) && Date.now() < deadline) {
    await sleep(200);
  }
  if (isAlive(pid)) {
    try {
      process.kill(pid, 'SIGKILL');
    } catch {
      // already gone
    }
  }
}

async function stopPid(name, pid, marker = '') {
  if (!isAlive(pid)) {
    return;
  }
  if (!cmdlineMatches(pid, marker)) {
    log(`pid ${pid} is not ${name} any more; not touching it.`);
    return;
  }
  log(`stopping ${name} (pid ${pid}) ...`);
  await terminate(pid);
}

async function stopPidFile(name, file, marker) {
  const pid = readPidFile(file);
  if (pid !== null) {
    await stopPid(name, pid, marker);
  }
  fs.rmSync(file, { force: true });
}

// The editor keeps its own pid file and log; both are fixed here so that "start" and "stop"
// always talk about the same server, whatever PID_FILE / LOG_FILE are set to in the environment.
function editorEnv(port) {
  return {
    ...process.env,
    HOST: WEB_EDITOR_HOST,
    PORT: String(port),
    TRANSLATION_ROOT,
    PID_FILE: WEB_EDITOR_PID_FILE,
    LOG_FILE: WEB_EDITOR_SERVER_LOG,
  };
}

function stopEditor() {
  if (!fs.existsSync(WEB_EDITOR_CONTROL)) {
    return;
  }
  spawnSync(process.execPath, [WEB_EDITOR_CONTROL, 'stop'], {
    cwd: WEB_EDITOR_DIR,
    env: editorEnv(webEditorPort),
    stdio: 'ignore',
    windowsHide: true,
    timeout: 15000,
  });
}

async function stopServicesOnce(force) {
  // When a second launcher was started, it took the pid files over: this instance must not stop
  // the services of the new one any more.
  const owner = readPidFile(LAUNCHER_PID_FILE);
  if (
    !force &&
    owner !== null &&
    owner !== process.pid &&
    isAlive(owner) &&
    cmdlineMatches(owner, 'run_bridge_stack')
  ) {
    log(`another launcher (pid ${owner}) took over: its services are left alone.`);
    return;
  }

  await stopPidFile('discord bridge', DISCORD_PID_FILE, 'main.py');
  await stopPidFile('skins_api', SKINS_PID_FILE, 'uvicorn main:app');
  stopEditor();

  // the processes below are already identified by interpreter, command line and working directory
  for (const pid of findPythonProcesses(BRIDGE_SCRIPT, DISCORD_DIR)) {
    await stopPid('discord bridge', pid);
  }
  for (const pid of findPythonProcesses(`uvicorn main:app --host ${HOST} --port ${PORT}`)) {
    await stopPid('skins_api', pid);
  }
}

// Ctrl+C, a failing start and the normal shutdown can all stop the services at the same time:
// they share one run, so nothing is stopped twice.
let stopPromise = null;
function stopServices(force = false) {
  if (!stopPromise) {
    stopPromise = stopServicesOnce(force).finally(() => {
      stopPromise = null;
    });
  }
  return stopPromise;
}

// "run_bridge_stack stop" from another terminal asks this process to shut down: it writes a
// request file that is polled here. That works the same on Linux and Windows, where there is no
// way to send a polite signal to another console application.
function watchStopRequest() {
  const timer = setInterval(() => {
    if (!fs.existsSync(STOP_REQUEST_FILE)) {
      return;
    }
    clearInterval(timer);
    stopRequested = true;
    log('stop requested by another run_bridge_stack process: stopping the services ...');
    killTree(editorChild);
    stopServices().catch(() => {});
  }, 1000);
  timer.unref();
}

// --- starting ---------------------------------------------------------------------------

async function startServices() {
  const systemPython = findSystemPython();
  if (!systemPython) {
    fail(
      'Python 3.8 or newer not found. Ubuntu/Debian: sudo apt install python3 python3-venv. ' +
        'Windows: install Python from https://www.python.org/ and enable "Add python.exe to PATH".'
    );
  }

  if (!fs.existsSync(VENV_PYTHON)) {
    log(`creating virtualenv in ${VENV_DIR} ...`);
    const result = runPython(systemPython.command, [...systemPython.args, '-m', 'venv', VENV_DIR]);
    if (result.error || result.status !== 0 || !fs.existsSync(VENV_PYTHON)) {
      fail('could not create the virtualenv (Ubuntu/Debian: sudo apt install python3-venv)');
    }
  }

  if (SKIP_INSTALL !== '1') {
    log('installing dependencies (the first start takes a few minutes) ...');
    for (const requirements of [path.join(SKINS_DIR, 'requires.txt'), path.join(DISCORD_DIR, 'requires.txt')]) {
      if (!fs.existsSync(requirements)) {
        continue;
      }
      // --quiet: no "Requirement already satisfied" spam on every start; pip still prints errors
      const result = runPython(VENV_PYTHON, [
        '-m',
        'pip',
        'install',
        '--quiet',
        '--disable-pip-version-check',
        '-r',
        requirements,
      ]);
      if (result.error || result.status !== 0) {
        fail(`pip install failed for ${requirements}`);
      }
    }
  } else {
    log('SKIP_INSTALL=1 -> skipping dependency installation.');
  }

  // the discord bridge reads discord/bridge.cfg (or $DISCORD_BRIDGE_CONFIG): fail before starting anything
  log('checking discord bridge config...');
  const check = runPython(VENV_PYTHON, [BRIDGE_SCRIPT, '--check-config'], { cwd: DISCORD_DIR });
  if (check.error || check.status !== 0) {
    fail(`fix the discord bridge config (template: ${path.join(DISCORD_DIR, 'bridge.cfg.example')})`);
  }

  // --- skins_api ---
  const bindError = await probePort(PORT, HOST);
  if (bindError === 'EADDRINUSE') {
    fail(`port ${PORT} is already in use, skins_api cannot bind to it (stop that process or set BRIDGE_PORT)`);
  }
  if (bindError === 'EADDRNOTAVAIL') {
    fail(`${HOST} does not belong to this machine, skins_api cannot bind to it (set BRIDGE_HOST to a local address, for example 127.0.0.1 or 0.0.0.0)`);
  }
  if (bindError) {
    fail(`cannot bind ${HOST}:${PORT}: ${bindError}`);
  }

  log(`starting skins_api on http://${urlHost(HOST)}:${PORT} ...`);
  const skins = spawnService(
    VENV_PYTHON,
    ['-m', 'uvicorn', 'main:app', '--host', HOST, '--port', String(PORT)],
    SKINS_DIR,
    SKINS_LOG_FILE
  );
  if (!skins.pid) {
    fail(`skins_api could not be started: ${skins.spawnError ? skins.spawnError.message : 'unknown error'}`);
  }
  writePidFile(SKINS_PID_FILE, skins.pid);

  const skinsUrl = `http://${urlHost(HEALTH_HOST)}:${PORT}/docs`;
  if (!(await waitForService('skins_api', skinsUrl, SKINS_LOG_FILE, 30, skins))) {
    fail(`skins_api failed to start (log: ${SKINS_LOG_FILE})`);
  }

  // --- web translate editor ---
  try {
    fs.mkdirSync(TRANSLATION_ROOT, { recursive: true });
  } catch {
    fail(`cannot create TRANSLATION_ROOT=${TRANSLATION_ROOT} (set TRANSLATION_ROOT to a writable directory)`);
  }

  log(`starting web translate editor on http://${urlHost(WEB_EDITOR_HOST)}:${webEditorPort} ...`);
  fs.mkdirSync(path.dirname(WEB_EDITOR_LOG_FILE), { recursive: true });
  const editorLogFd = fs.openSync(WEB_EDITOR_LOG_FILE, 'a');
  let editor;
  try {
    editor = spawn(process.execPath, [WEB_EDITOR_CONTROL, 'start'], {
      cwd: WEB_EDITOR_DIR,
      env: editorEnv(webEditorPort),
      detached: !IS_WINDOWS, // own process group, so that npm can be stopped together with the launcher
      windowsHide: true,
      stdio: ['ignore', editorLogFd, editorLogFd],
    });
    editorChild = editor;
  } finally {
    fs.closeSync(editorLogFd);
  }

  // the first start installs the npm packages and builds the frontend: that can take minutes
  const editorExit = await waitExit(editor, WEB_EDITOR_WAIT * 1000);
  editorChild = null;
  if (editorExit.timedOut) {
    showLog(WEB_EDITOR_LOG_FILE);
    fail(`the web translate editor launcher did not finish within ${WEB_EDITOR_WAIT}s (raise WEB_EDITOR_TRANSLATE_WAIT)`);
  }
  if (editorExit.code !== 0) {
    showLog(WEB_EDITOR_LOG_FILE);
    showLog(WEB_EDITOR_SERVER_LOG);
    fail('web translate editor failed to start');
  }

  // the launcher prints "PORT=<n>" when the requested port was busy and it picked another one
  const selectedPort = readSelectedPort(WEB_EDITOR_LOG_FILE);
  if (selectedPort !== null && selectedPort !== webEditorPort) {
    log(`port ${webEditorPort} was busy: the web translate editor uses port ${selectedPort}.`);
    webEditorPort = selectedPort;
  }

  let editorReady = false;
  for (const url of [
    `http://${urlHost(WEB_EDITOR_HEALTH_HOST)}:${webEditorPort}/api/health`,
    `http://${urlHost(WEB_EDITOR_HEALTH_HOST)}:${webEditorPort}/`,
  ]) {
    if (await waitForHttp(url, 15)) {
      editorReady = true;
      break;
    }
  }
  if (!editorReady) {
    log(`the web translate editor did not answer on port ${webEditorPort}.`);
    showLog(WEB_EDITOR_LOG_FILE);
    showLog(WEB_EDITOR_SERVER_LOG);
    fail('web translate editor failed to start');
  }

  await checkNetworkBind('web translate editor', webEditorPort, WEB_EDITOR_HOST);

  // --- discord bridge ---
  log('starting discord...');
  const discord = spawnService(VENV_PYTHON, [BRIDGE_SCRIPT], DISCORD_DIR, DISCORD_LOG_FILE);
  if (!discord.pid) {
    fail(`discord bridge could not be started: ${discord.spawnError ? discord.spawnError.message : 'unknown error'}`);
  }
  writePidFile(DISCORD_PID_FILE, discord.pid);

  await sleep(2000);
  if (discord.exited || !isAlive(discord.pid)) {
    showLog(DISCORD_LOG_FILE);
    fail(`discord bridge failed to start (log: ${DISCORD_LOG_FILE})`);
  }

  const editorPid = readPidFile(WEB_EDITOR_PID_FILE);
  log('all services started.');
  log(`skins_api               pid=${skins.pid} log=${SKINS_LOG_FILE}`);
  log(`web translate editor    pid=${editorPid ?? '?'} log=${WEB_EDITOR_SERVER_LOG}`);
  log(`discord bridge          pid=${discord.pid} log=${DISCORD_LOG_FILE}`);
  log(`skins_api URL:          http://${urlHost(HOST)}:${PORT}`);
  log(`web editor local:       http://127.0.0.1:${webEditorPort}`);
  log(`web editor network:     http://${urlHost(publicHost())}:${webEditorPort}`);
  log(`translation root:       ${TRANSLATION_ROOT}`);
  log('press Ctrl+C to stop.');

  const bridgeExit = await waitExit(discord);
  if (signalExitCode !== null) {
    await stopServices();
    return signalExitCode;
  }
  if (stopRequested) {
    await stopServices();
    return 0;
  }
  if (bridgeExit.signal === 'SIGTERM' || bridgeExit.signal === 'SIGINT') {
    log('discord bridge was stopped; stopping the other services.');
    await stopServices();
    return 0;
  }
  const code = typeof bridgeExit.code === 'number' ? bridgeExit.code : 1;
  log(`discord bridge exited with code ${code}; stopping the other services.`);
  await stopServices();
  return code;
}

function readSelectedPort(logFile) {
  try {
    const content = fs.readFileSync(logFile, 'utf8');
    const matches = [...content.matchAll(/^PORT=(\d+)\s*$/gm)];
    if (matches.length === 0) {
      return null;
    }
    const port = Number(matches[matches.length - 1][1]);
    return Number.isInteger(port) && port > 0 && port <= 65535 ? port : null;
  } catch {
    return null;
  }
}

async function start() {
  log('checking directories and tools...');
  for (const dir of [SKINS_DIR, DISCORD_DIR, WEB_EDITOR_DIR]) {
    if (!fs.existsSync(dir) || !fs.statSync(dir).isDirectory()) {
      fail(`missing directory: ${dir}`);
    }
  }
  if (!fs.existsSync(WEB_EDITOR_CONTROL)) {
    fail(`missing script: ${WEB_EDITOR_CONTROL}`);
  }

  fs.mkdirSync(RUN_DIR, { recursive: true });
  fs.rmSync(STOP_REQUEST_FILE, { force: true }); // left behind by a launcher that was killed
  writePidFile(LAUNCHER_PID_FILE, process.pid);
  process.on('exit', () => {
    if (readPidFile(LAUNCHER_PID_FILE) !== process.pid) {
      return; // another launcher took over and owns the run directory now
    }
    fs.rmSync(LAUNCHER_PID_FILE, { force: true });
    fs.rmSync(STOP_REQUEST_FILE, { force: true });
  });

  log('stopping components of an earlier start...');
  await stopServices();
  watchStopRequest();

  try {
    return await startServices();
  } catch (error) {
    await stopServices();
    throw error;
  }
}

async function stop() {
  const launcherPid = readPidFile(LAUNCHER_PID_FILE);
  const launcherRunning =
    launcherPid !== null &&
    launcherPid !== process.pid &&
    isAlive(launcherPid) &&
    cmdlineMatches(launcherPid, 'run_bridge_stack');

  if (launcherRunning) {
    log(`asking the running launcher (pid ${launcherPid}) to stop ...`);
    fs.writeFileSync(STOP_REQUEST_FILE, `${process.pid}\n`);
    const deadline = Date.now() + 30000;
    while (isAlive(launcherPid) && Date.now() < deadline) {
      await sleep(200);
    }
    if (!isAlive(launcherPid)) {
      log('stopped.');
      return 0;
    }
    log('the launcher did not stop in time; stopping the services directly ...');
  }

  await stopServices(true);
  fs.rmSync(STOP_REQUEST_FILE, { force: true });
  if (!launcherRunning) {
    fs.rmSync(LAUNCHER_PID_FILE, { force: true }); // stale file of a launcher that was killed
  }
  log('stopped.');
  return 0;
}

function status() {
  const launcherPid = readPidFile(LAUNCHER_PID_FILE);
  if (launcherPid !== null && isAlive(launcherPid) && cmdlineMatches(launcherPid, 'run_bridge_stack')) {
    log(`launcher: running (pid ${launcherPid})`);
  } else {
    log('launcher: not running');
  }
  const services = [
    ['skins_api', SKINS_PID_FILE, SKINS_LOG_FILE, 'uvicorn main:app'],
    ['web translate editor', WEB_EDITOR_PID_FILE, WEB_EDITOR_SERVER_LOG, 'server/index.mjs'],
    ['discord bridge', DISCORD_PID_FILE, DISCORD_LOG_FILE, 'main.py'],
  ];
  for (const [name, pidFile, logFile, marker] of services) {
    const pid = readPidFile(pidFile);
    if (pid !== null && isAlive(pid) && cmdlineMatches(pid, marker)) {
      log(`${name}: running (pid ${pid}, log ${logFile})`);
    } else {
      log(`${name}: not running`);
    }
  }
  return 0;
}

function usage() {
  console.log('Usage: node run_bridge_stack.mjs [start|stop|status]');
  console.log('');
  console.log('Environment:');
  console.log('  BRIDGE_HOST [192.124.189.87, or 127.0.0.1 on other machines]   BRIDGE_PORT [8000]');
  console.log('  BRIDGE_HEALTH_HOST [BRIDGE_HOST]        BRIDGE_PUBLIC_HOST');
  console.log('  WEB_EDITOR_TRANSLATE_HOST [0.0.0.0]     WEB_EDITOR_TRANSLATE_PORT [3001]');
  console.log('  WEB_EDITOR_TRANSLATE_HEALTH_HOST [127.0.0.1]');
  console.log('  WEB_EDITOR_TRANSLATE_WAIT [300]         TRANSLATION_ROOT [<repo>/server_lang]');
  console.log('  SKIP_INSTALL [0]                        VENV_DIR [<tools>/.venv]   RUN_DIR [<tools>/.run]');
  console.log('  SKINS_LOG_FILE / DISCORD_LOG_FILE / WEB_EDITOR_TRANSLATE_LOG_FILE');
  console.log('  DISCORD_BRIDGE_CONFIG [discord/bridge.cfg]');
}

// --- entry point ------------------------------------------------------------------------

function installSignalHandlers() {
  for (const [signal, code] of [['SIGINT', 130], ['SIGTERM', 143]]) {
    process.on(signal, () => {
      if (signalExitCode !== null) {
        return;
      }
      signalExitCode = code;
      log(`received ${signal}: stopping the services ...`);
      killTree(editorChild);
      stopServices().catch(() => {});
    });
  }
}

async function main() {
  const command = process.argv[2] || 'start';
  switch (command) {
    case 'start':
      installSignalHandlers();
      return start();
    case 'stop':
      log('stopping the bridge stack ...');
      return stop();
    case 'status':
      return status();
    case 'help':
    case '--help':
    case '-h':
      usage();
      return 0;
    default:
      console.error(`[bridge] unknown command: ${command}`);
      usage();
      return 1;
  }
}

main().then(
  (code) => process.exit(code),
  (error) => {
    if (signalExitCode === null && !stopRequested) {
      console.error(`[bridge] ERROR: ${error && error.message ? error.message : error}`);
    }
    process.exit(signalExitCode !== null ? signalExitCode : stopRequested ? 0 : 1);
  }
);
