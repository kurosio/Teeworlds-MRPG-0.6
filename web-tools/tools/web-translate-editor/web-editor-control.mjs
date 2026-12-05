#!/usr/bin/env node
// Start, stop and inspect the translation web editor in the background.
// Works on Linux, macOS and Windows: the thin start-web-editor.cmd wrapper and the
// npm scripts ("web", "web:stop", "web:restart", "web:logs", "dev:full") call this file.
//
//   node web-editor-control.mjs start      install/build when needed, start in the background
//   node web-editor-control.mjs stop       stop the background server
//   node web-editor-control.mjs restart    stop, then start
//   node web-editor-control.mjs status     print whether it is running
//   node web-editor-control.mjs logs       show the log and follow it (Ctrl+C to leave)
//   node web-editor-control.mjs rebuild    npm install (if needed) and npm run build
//   node web-editor-control.mjs dev        API server + vite dev server in the foreground
//
// Environment:
//   TRANSLATION_ROOT  directory with the server_lang files
//                     [/root/mmorpg/server_lang when it exists, otherwise <repo>/server_lang]
//   HOST              bind address of the API server [0.0.0.0]
//   PORT / API_PORT   port of the API server [3001]; "start" moves to the next free port when it is busy
//   PID_FILE          [<app>/.web-editor.pid]
//   LOG_FILE          [<app>/web-editor.log]

import { spawn, spawnSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { env, firstLanAddress, isAlive, probePort, readCmdline, readPidFile, readTail, sleep } from '../lib/launcher-utils.mjs';

const IS_WINDOWS = process.platform === 'win32';
const APP_DIR = path.dirname(fileURLToPath(import.meta.url));
const SERVER_SCRIPT = path.join(APP_DIR, 'server', 'index.mjs');
const PROD_TRANSLATION_ROOT = '/root/mmorpg/server_lang';
const REPO_TRANSLATION_ROOT = path.resolve(APP_DIR, '..', '..', '..', 'server_lang');

function parsePort(value, name) {
  const port = Number(value);
  if (!Number.isInteger(port) || port < 1 || port > 65535) {
    fail(`${name} must be a number between 1 and 65535 (got "${value}")`);
  }
  return port;
}

const TRANSLATION_ROOT = path.resolve(
  env('TRANSLATION_ROOT', fs.existsSync(PROD_TRANSLATION_ROOT) ? PROD_TRANSLATION_ROOT : REPO_TRANSLATION_ROOT)
);
const HOST = env('HOST', '0.0.0.0');
const REQUESTED_PORT = parsePort(env('PORT', env('API_PORT', '3001')), 'PORT');
const PID_FILE = path.resolve(env('PID_FILE', path.join(APP_DIR, '.web-editor.pid')));
const LOG_FILE = path.resolve(env('LOG_FILE', path.join(APP_DIR, 'web-editor.log')));

// --- helpers ----------------------------------------------------------------------------

function log(message) {
  console.log(message);
}

function fail(message) {
  console.error(`[web-editor] ERROR: ${message}`);
  process.exit(1);
}

function readPid() {
  return readPidFile(PID_FILE);
}

// The pid file can outlive the process and the pid can be reused: on Linux make sure that the
// process really is this server before signalling it. Elsewhere this cannot be checked cheaply.
function isOurServer(pid) {
  if (IS_WINDOWS || !fs.existsSync('/proc')) {
    return true;
  }
  const cmdline = readCmdline(pid);
  return cmdline !== null && (cmdline.includes(SERVER_SCRIPT) || cmdline.includes('server/index.mjs'));
}

function tailFile(file, lines) {
  const all = readTail(file).split('\n');
  if (all.length > 0 && all[all.length - 1] === '') {
    all.pop();
  }
  return all.slice(-lines).join('\n');
}

async function findFreePort(startPort) {
  let lastError = null;
  for (let port = startPort; port <= Math.min(startPort + 100, 65535); port += 1) {
    lastError = await probePort(port, HOST);
    if (lastError === null) {
      return port;
    }
  }
  fail(`no free port between ${startPort} and ${Math.min(startPort + 100, 65535)} (last error: ${lastError})`);
}

function npmCommand() {
  return IS_WINDOWS ? 'npm.cmd' : 'npm';
}

function npmOptions(extra = {}) {
  return {
    cwd: APP_DIR,
    stdio: 'inherit',
    windowsHide: true,
    // Windows cannot execute .cmd files directly: they have to go through cmd.exe
    shell: IS_WINDOWS,
    ...extra,
  };
}

function runNpm(args) {
  const result = spawnSync(npmCommand(), args, npmOptions());
  if (result.error) {
    fail(`could not run npm: ${result.error.message}`);
  }
  if (result.status !== 0) {
    fail(`npm ${args.join(' ')} failed with code ${result.status}`);
  }
}

function installDeps() {
  if (!fs.existsSync(path.join(APP_DIR, 'node_modules'))) {
    log('Installing npm dependencies...');
    runNpm(['install']);
  }
}

function buildApp() {
  if (!fs.existsSync(path.join(APP_DIR, 'dist'))) {
    log('Building frontend...');
    runNpm(['run', 'build']);
  }
}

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

  for (let i = 0; i < 50 && isAlive(pid); i += 1) {
    await sleep(200);
  }
  if (isAlive(pid)) {
    log('Process did not stop gracefully. Killing...');
    try {
      process.kill(pid, 'SIGKILL');
    } catch {
      // already gone
    }
  }
}

// Stops a child together with everything it started (npm run ... spawns a shell that spawns node).
function killTree(child, signal = 'SIGTERM') {
  if (!child.pid || !isAlive(child.pid)) {
    return;
  }
  if (IS_WINDOWS) {
    spawnSync('taskkill', ['/PID', String(child.pid), '/T', '/F'], { stdio: 'ignore', windowsHide: true });
    return;
  }
  try {
    process.kill(-child.pid, signal); // negative pid = the process group of the detached child
  } catch {
    try {
      child.kill(signal);
    } catch {
      // already gone
    }
  }
}

// --- commands ---------------------------------------------------------------------------

async function start() {
  installDeps();
  buildApp();

  const oldPid = readPid();
  if (oldPid !== null && isAlive(oldPid) && isOurServer(oldPid)) {
    log(`Web editor is already running. PID: ${oldPid}`);
    log('Stop it first: node web-editor-control.mjs stop');
    return 0;
  }
  if (oldPid !== null) {
    fs.rmSync(PID_FILE, { force: true });
  }

  const port = await findFreePort(REQUESTED_PORT);
  if (port !== REQUESTED_PORT) {
    log(`Port ${REQUESTED_PORT} is busy. Using free port ${port} instead.`);
  }

  log('Starting web editor...');
  log(`TRANSLATION_ROOT=${TRANSLATION_ROOT}`);
  log(`HOST=${HOST}`);
  log(`PORT=${port}`);

  fs.mkdirSync(path.dirname(LOG_FILE), { recursive: true });
  fs.mkdirSync(path.dirname(PID_FILE), { recursive: true });

  const logFd = fs.openSync(LOG_FILE, 'a');
  let child;
  let spawnError = null;
  try {
    child = spawn(process.execPath, [SERVER_SCRIPT], {
      cwd: APP_DIR,
      env: { ...process.env, HOST, PORT: String(port), TRANSLATION_ROOT },
      detached: true,
      windowsHide: true,
      stdio: ['ignore', logFd, logFd],
    });
    child.on('error', (error) => {
      spawnError = error;
    });
  } finally {
    fs.closeSync(logFd);
  }
  child.unref();

  if (!child.pid) {
    fail(`Failed to start. ${spawnError ? spawnError.message : 'node could not be executed'} Log: ${LOG_FILE}`);
  }
  fs.writeFileSync(PID_FILE, `${child.pid}\n`);

  await sleep(1000);

  if (spawnError || !isAlive(child.pid)) {
    log(`Failed to start. Log: ${LOG_FILE}`);
    const tail = tailFile(LOG_FILE, 80);
    if (tail) {
      console.log(tail);
    }
    fs.rmSync(PID_FILE, { force: true });
    return 1;
  }

  log(`Started. PID: ${child.pid}`);
  log(`Local URL:  http://127.0.0.1:${port}`);
  const ip = firstLanAddress();
  log(`Remote URL: http://${ip || 'YOUR_SERVER_IP'}:${port}`);
  log(`Log file: ${LOG_FILE}`);
  return 0;
}

async function stop() {
  const pid = readPid();
  if (pid === null) {
    log('No PID file found. Nothing to stop.');
    return 0;
  }

  if (isAlive(pid) && isOurServer(pid)) {
    log(`Stopping PID ${pid}...`);
    await terminate(pid);
  } else {
    log('Process is not running.');
  }

  fs.rmSync(PID_FILE, { force: true });
  return 0;
}

function status() {
  const pid = readPid();
  if (pid !== null && isAlive(pid) && isOurServer(pid)) {
    log(`Running. PID: ${pid}`);
    log(`Log file: ${LOG_FILE}`);
    return 0;
  }
  log('Not running.');
  return 0;
}

async function logs() {
  fs.mkdirSync(path.dirname(LOG_FILE), { recursive: true });
  if (!fs.existsSync(LOG_FILE)) {
    fs.writeFileSync(LOG_FILE, '');
  }

  // like "tail -f": the last lines first, then everything that is appended
  const initial = tailFile(LOG_FILE, 10);
  if (initial) {
    console.log(initial);
  }

  let offset = fs.statSync(LOG_FILE).size;
  for (;;) {
    await sleep(500);
    let size;
    try {
      size = fs.statSync(LOG_FILE).size;
    } catch {
      continue;
    }
    if (size < offset) {
      offset = 0; // the file was truncated
    }
    if (size > offset) {
      const fd = fs.openSync(LOG_FILE, 'r');
      try {
        const buffer = Buffer.alloc(size - offset);
        fs.readSync(fd, buffer, 0, buffer.length, offset);
        process.stdout.write(buffer);
      } finally {
        fs.closeSync(fd);
      }
      offset = size;
    }
  }
}

function rebuild() {
  installDeps();
  runNpm(['run', 'build']);
  return 0;
}

// Runs the API server and the vite dev server (which proxies /api to the API server) together.
async function dev() {
  installDeps();

  const children = [];
  let stopping = false;

  const stopAll = (code) => {
    if (stopping) {
      return;
    }
    stopping = true;
    for (const child of children) {
      killTree(child);
    }
    process.exit(code);
  };

  process.on('SIGINT', () => stopAll(130));
  process.on('SIGTERM', () => stopAll(143));

  // On Linux/macOS the children get their own process group so that they can be stopped together
  // with everything they spawn; on Windows they stay attached to the console (Ctrl+C reaches them).
  const childOptions = {
    cwd: APP_DIR,
    stdio: 'inherit',
    windowsHide: true,
    detached: !IS_WINDOWS,
  };

  const api = spawn(process.execPath, [SERVER_SCRIPT], {
    ...childOptions,
    env: { ...process.env, HOST, PORT: String(REQUESTED_PORT), TRANSLATION_ROOT },
  });
  children.push(api);

  // run vite through node directly: "npm run dev" would add an extra shell process
  const viteScript = path.join(APP_DIR, 'node_modules', 'vite', 'bin', 'vite.js');
  const vite = fs.existsSync(viteScript)
    ? spawn(process.execPath, [viteScript], childOptions)
    : spawn(npmCommand(), ['run', 'dev'], npmOptions({ detached: !IS_WINDOWS }));
  children.push(vite);

  for (const child of children) {
    child.on('error', (error) => {
      console.error(`[web-editor] ${error.message}`);
      stopAll(1);
    });
    child.on('exit', (code, signal) => {
      if (!stopping) {
        console.error(`[web-editor] ${child === api ? 'API server' : 'vite'} stopped (${signal || code}); stopping the other one.`);
        stopAll(typeof code === 'number' ? code : 1);
      }
    });
  }

  // keep the process alive until one of the children exits
  await new Promise(() => {});
  return 0;
}

// --- entry point ------------------------------------------------------------------------

const command = process.argv[2] || 'start';
const commands = { start, stop, restart: async () => (await stop()) === 0 && (await start()), status, logs, rebuild, dev };

if (!Object.prototype.hasOwnProperty.call(commands, command)) {
  console.error('Usage: node web-editor-control.mjs {start|stop|restart|status|logs|rebuild|dev}');
  console.error('Env: TRANSLATION_ROOT=<dir> HOST=0.0.0.0 PORT=3001');
  process.exit(1);
}

try {
  const code = await commands[command]();
  process.exit(code);
} catch (error) {
  console.error(`[web-editor] ERROR: ${error && error.message ? error.message : error}`);
  process.exit(1);
}
