import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);
const DEFAULT_REPO_ROOT = path.resolve(__dirname, '..');

function resolveUserExportersRoot() {
  if (process.platform === 'win32') {
    const base =
      process.env.LOCALAPPDATA?.trim() ||
      process.env.APPDATA?.trim() ||
      process.env.TEMP?.trim() ||
      '.';
    return path.join(base, 'QiTideLangRigStudio', 'exporters');
  }
  const home = process.env.HOME?.trim() || '.';
  return path.join(home, '.local', 'share', 'qitide_langrig_studio', 'exporters');
}

function collectManifestFilesFromDir(dirPath, outSet) {
  if (!dirPath || !fs.existsSync(dirPath)) return;
  let stat;
  try {
    stat = fs.statSync(dirPath);
  } catch {
    return;
  }
  if (stat.isFile() && dirPath.toLowerCase().endsWith('.json')) {
    outSet.add(path.resolve(dirPath));
    return;
  }
  if (!stat.isDirectory()) return;

  const direct = path.join(dirPath, 'exporter.plugin.json');
  if (fs.existsSync(direct) && fs.statSync(direct).isFile()) {
    outSet.add(path.resolve(direct));
  }

  let entries = [];
  try {
    entries = fs.readdirSync(dirPath, { withFileTypes: true });
  } catch {
    return;
  }
  for (const entry of entries) {
    if (!entry.isDirectory()) continue;
    if (entry.name.startsWith('.') || entry.name === 'node_modules' || entry.name === 'build') {
      continue;
    }
    const candidate = path.join(dirPath, entry.name, 'exporter.plugin.json');
    if (fs.existsSync(candidate)) {
      try {
        if (fs.statSync(candidate).isFile()) {
          outSet.add(path.resolve(candidate));
        }
      } catch {
        // Ignore unreadable entries
      }
    }
  }
}

function resolveExecutable(manifestDir, rawCommand) {
  if (!rawCommand || typeof rawCommand !== 'string') return null;
  const trimmed = rawCommand.trim();
  if (!trimmed) return null;
  if (path.isAbsolute(trimmed)) {
    return fs.existsSync(trimmed) ? trimmed : null;
  }
  if (trimmed.includes('/') || trimmed.includes('\\') || trimmed.startsWith('.')) {
    const abs = path.resolve(manifestDir, trimmed);
    return fs.existsSync(abs) ? abs : null;
  }
  // Bare command name (e.g. "node", "python") resolved via PATH
  return trimmed;
}

function parsePluginManifest(manifestPath) {
  let raw;
  try {
    raw = JSON.parse(fs.readFileSync(manifestPath, 'utf8'));
  } catch {
    return null;
  }
  if (!raw || typeof raw !== 'object') return null;
  if (typeof raw.id !== 'string' || !raw.id.trim()) return null;
  if (typeof raw.command !== 'string' || !raw.command.trim()) return null;

  const manifestDir = path.dirname(manifestPath);
  const resolvedCommand = resolveExecutable(manifestDir, raw.command);

  let effectiveCommand = resolvedCommand;
  let commandPrefixArgs = [];
  let commandAvailable = Boolean(resolvedCommand);

  if (!commandAvailable && Array.isArray(raw.fallbackCommands) && raw.fallbackCommands.length > 0) {
    const fbCmd = resolveExecutable(manifestDir, String(raw.fallbackCommands[0] || ''));
    if (fbCmd) {
      effectiveCommand = fbCmd;
      commandPrefixArgs = raw.fallbackCommands.slice(1).map((a) => {
        const s = String(a);
        if (s.includes('/') || s.includes('\\') || s.endsWith('.mjs') || s.endsWith('.js') || s.endsWith('.py')) {
          const cand = path.resolve(manifestDir, s);
          return fs.existsSync(cand) ? cand : s;
        }
        return s;
      });
      commandAvailable = true;
    }
  }

  const options = Array.isArray(raw.options)
    ? raw.options
        .filter((o) => o && typeof o === 'object' && typeof o.key === 'string' && typeof o.flag === 'string')
        .map((o) => ({
          key: o.key.trim(),
          type: o.type === 'select' || o.type === 'string' ? o.type : 'bool',
          label: typeof o.label === 'string' ? o.label : o.key,
          labelZh: typeof o.labelZh === 'string' ? o.labelZh : typeof o.label === 'string' ? o.label : o.key,
          flag: o.flag.trim(),
          invertBool: Boolean(o.invertBool),
          choices: Array.isArray(o.choices) ? o.choices.map((c) => String(c)) : undefined,
          default: o.default,
        }))
    : [];

  return {
    id: raw.id.trim(),
    name: typeof raw.name === 'string' && raw.name.trim() ? raw.name.trim() : raw.id.trim(),
    nameZh:
      typeof raw.nameZh === 'string' && raw.nameZh.trim()
        ? raw.nameZh.trim()
        : typeof raw.name === 'string' && raw.name.trim()
          ? raw.name.trim()
          : raw.id.trim(),
    description: typeof raw.description === 'string' ? raw.description : '',
    descriptionZh:
      typeof raw.descriptionZh === 'string'
        ? raw.descriptionZh
        : typeof raw.description === 'string'
          ? raw.description
          : '',
    outputType: raw.outputType === 'file' ? 'file' : 'directory',
    defaultOutFolder:
      typeof raw.defaultOutFolder === 'string' && raw.defaultOutFolder.trim()
        ? raw.defaultOutFolder.trim()
        : `exported_${raw.id.trim().replace(/[^a-zA-Z0-9_-]+/g, '_')}`,
    manifestPath,
    manifestDir,
    command: raw.command.trim(),
    effectiveCommand,
    commandPrefixArgs,
    available: commandAvailable,
    args: Array.isArray(raw.args) ? raw.args.map((a) => String(a)) : ['--input', '{input}', '--out', '{outPath}'],
    idFlag: typeof raw.idFlag === 'string' ? raw.idFlag.trim() : '',
    nameFlag: typeof raw.nameFlag === 'string' ? raw.nameFlag.trim() : '',
    options,
  };
}

/**
 * Discovers locally installed external exporter plugins (`exporter.plugin.json`).
 *
 * Search order (first manifest per plugin `id` wins):
 * 1. Explicit `extraPaths` passed by caller
 * 2. `LANGRIG_EXTERNAL_EXPORTERS` env var (path.delimiter separated paths/files)
 * 3. `<repoRoot>/exporters/*` and sibling directories `<repoRoot>/../*`
 * 4. User app-data `%LOCALAPPDATA%/QiTideLangRigStudio/exporters/*`
 */
export function discoverExternalExporters({ repoRoot = DEFAULT_REPO_ROOT, extraPaths = [] } = {}) {
  const manifestPaths = new Set();

  for (const p of extraPaths) {
    collectManifestFilesFromDir(p, manifestPaths);
  }

  const envRaw = process.env.LANGRIG_EXTERNAL_EXPORTERS || '';
  if (envRaw.trim()) {
    for (const seg of envRaw.split(path.delimiter)) {
      const trimmed = seg.trim();
      if (trimmed) collectManifestFilesFromDir(trimmed, manifestPaths);
    }
  }

  const absRepo = path.resolve(repoRoot);
  collectManifestFilesFromDir(path.join(absRepo, 'exporters'), manifestPaths);
  const parentDir = path.dirname(absRepo);
  if (parentDir && parentDir !== absRepo) {
    collectManifestFilesFromDir(parentDir, manifestPaths);
  }
  collectManifestFilesFromDir(resolveUserExportersRoot(), manifestPaths);

  const byId = new Map();
  for (const manifestPath of manifestPaths) {
    const parsed = parsePluginManifest(manifestPath);
    if (!parsed) continue;
    if (!byId.has(parsed.id)) {
      byId.set(parsed.id, parsed);
    }
  }

  return Array.from(byId.values()).sort((a, b) => a.id.localeCompare(b.id));
}

export function runExternalExporter({
  pluginId,
  inputPath,
  outPath,
  id,
  name,
  options = {},
  repoRoot = DEFAULT_REPO_ROOT,
  extraPaths = [],
}) {
  if (!pluginId || typeof pluginId !== 'string') {
    return { ok: false, error: 'MISSING_PLUGIN_ID' };
  }
  if (!inputPath || !fs.existsSync(inputPath)) {
    return { ok: false, error: `Input LangRig manifest not found: ${inputPath || '(empty)'}` };
  }
  if (!outPath || typeof outPath !== 'string' || !outPath.trim()) {
    return { ok: false, error: 'MISSING_OUT_PATH' };
  }

  const plugins = discoverExternalExporters({ repoRoot, extraPaths });
  const plugin = plugins.find((p) => p.id === pluginId.trim());
  if (!plugin) {
    return {
      ok: false,
      error: `External exporter plugin not found: "${pluginId}". Available: ${plugins.map((p) => p.id).join(', ') || '(none)'}`,
    };
  }
  if (!plugin.available || !plugin.effectiveCommand) {
    return {
      ok: false,
      error: `External exporter "${plugin.id}" executable not found: ${plugin.command} (manifest: ${plugin.manifestPath})`,
    };
  }

  const absInput = path.resolve(inputPath);
  const absOut = path.resolve(outPath.trim());
  const outDir = plugin.outputType === 'directory' ? absOut : path.dirname(absOut);
  fs.mkdirSync(outDir, { recursive: true });

  const cleanId = typeof id === 'string' && id.trim() ? id.trim() : '';
  const cleanName = typeof name === 'string' && name.trim() ? name.trim() : '';

  const subst = (token) =>
    token
      .replaceAll('{input}', absInput)
      .replaceAll('{outPath}', absOut)
      .replaceAll('{outDir}', outDir)
      .replaceAll('{id}', cleanId)
      .replaceAll('{name}', cleanName);

  const cliArgs = [...plugin.commandPrefixArgs, ...plugin.args.map(subst)];

  if (plugin.idFlag && cleanId) {
    cliArgs.push(plugin.idFlag, cleanId);
  }
  if (plugin.nameFlag && cleanName) {
    cliArgs.push(plugin.nameFlag, cleanName);
  }

  const optMap = options && typeof options === 'object' ? options : {};
  for (const def of plugin.options) {
    const val = Object.prototype.hasOwnProperty.call(optMap, def.key) ? optMap[def.key] : def.default;
    if (def.type === 'bool') {
      const truthy = Boolean(val);
      const shouldAdd = def.invertBool ? !truthy : truthy;
      if (shouldAdd) cliArgs.push(def.flag);
    } else if (val !== undefined && val !== null && String(val).trim() !== '') {
      cliArgs.push(def.flag, String(val).trim());
    }
  }

  const proc = spawnSync(plugin.effectiveCommand, cliArgs, {
    cwd: plugin.manifestDir,
    encoding: 'utf8',
    windowsHide: true,
  });

  if (proc.error) {
    return {
      ok: false,
      pluginId: plugin.id,
      error: `Failed to execute "${plugin.effectiveCommand}": ${proc.error.message}`,
    };
  }

  const stdoutStr = (proc.stdout || '').trim();
  const stderrStr = (proc.stderr || '').trim();

  if (proc.status !== 0) {
    return {
      ok: false,
      pluginId: plugin.id,
      exitCode: proc.status,
      error: [stderrStr, stdoutStr].filter(Boolean).join('\n') || `Plugin exited with code ${proc.status}`,
    };
  }

  let parsed = null;
  const jsonStart = stdoutStr.indexOf('{');
  if (jsonStart >= 0) {
    try {
      const candidate = JSON.parse(stdoutStr.slice(jsonStart));
      if (candidate && typeof candidate === 'object') parsed = candidate;
    } catch {
      // Non-JSON stdout is allowed
    }
  }

  return {
    ok: parsed?.ok !== false,
    pluginId: plugin.id,
    pluginName: plugin.name,
    outPath: parsed?.outPath || parsed?.outDir || absOut,
    ...(parsed || {}),
    ...(parsed ? {} : stdoutStr ? { stdout: stdoutStr } : {}),
  };
}
