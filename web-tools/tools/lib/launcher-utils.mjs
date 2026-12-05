// Helpers shared by the host launchers of web-tools/tools:
//   run_bridge_stack.mjs                        the whole bridge stack
//   web-translate-editor/web-editor-control.mjs the translation editor alone
// Only Node.js built-ins, like the launchers themselves.

import fs from 'node:fs';
import net from 'node:net';
import os from 'node:os';

/** Environment variable, or the fallback when it is unset or empty. */
export function env(name, fallback) {
  const value = process.env[name];
  return value === undefined || value === '' ? fallback : value;
}

export function sleep(ms) {
  return new Promise((resolve) => setTimeout(resolve, ms));
}

/** True while a process with this pid exists (EPERM: it belongs to another user). */
export function isAlive(pid) {
  if (!Number.isInteger(pid) || pid <= 0) {
    return false;
  }
  try {
    process.kill(pid, 0);
    return true;
  } catch (error) {
    return error.code === 'EPERM';
  }
}

/** The pid stored in a pid file, or null when the file is missing or does not hold a pid. */
export function readPidFile(file) {
  try {
    const pid = Number(fs.readFileSync(file, 'utf8').trim());
    return Number.isInteger(pid) && pid > 0 ? pid : null;
  } catch {
    return null;
  }
}

/** The command line of a process on Linux; null where it cannot be read. */
export function readCmdline(pid) {
  if (process.platform === 'win32' || !fs.existsSync('/proc')) {
    return null;
  }
  try {
    return fs.readFileSync(`/proc/${pid}/cmdline`, 'utf8').replace(/\0/g, ' ');
  } catch {
    return null;
  }
}

/** Reads the end of a file without loading a log that grew over months completely into memory. */
export function readTail(file, maxBytes = 65536) {
  let fd;
  try {
    fd = fs.openSync(file, 'r');
    const size = fs.fstatSync(fd).size;
    const length = Math.min(size, maxBytes);
    const buffer = Buffer.alloc(length);
    fs.readSync(fd, buffer, 0, length, size - length);
    return buffer.toString('utf8');
  } catch {
    return '';
  } finally {
    if (fd !== undefined) {
      fs.closeSync(fd);
    }
  }
}

/** The first non-internal IPv4 address of this machine, or null when there is none. */
export function firstLanAddress() {
  for (const addresses of Object.values(os.networkInterfaces())) {
    for (const address of addresses || []) {
      if (address.family === 'IPv4' && !address.internal) {
        return address.address;
      }
    }
  }
  return null;
}

/** Resolves with null when the port can be used, otherwise with the error code. */
export function probePort(port, host) {
  return new Promise((resolve) => {
    const server = net.createServer();
    server.once('error', (error) => resolve(error.code || 'ERROR'));
    server.once('listening', () => server.close(() => resolve(null)));
    server.listen({ port, host });
  });
}
