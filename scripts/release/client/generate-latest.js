const fs = require('fs');
const path = require('path');
const crypto = require('crypto');

const releasesDir = path.resolve(__dirname, '../../../release/client');
const latestJsonPath = path.join(releasesDir, 'latest.json');

// Sync endpoint advertised to clients. The desktop app prefers this over its
// built-in default, so it can be moved without shipping a new client.
const SYNC_SERVER_URL = 'https://prettytext.cc/api/v1';

/**
 * Check if a version string is valid (e.g., 1.2.3.4)
 */
function isValidVersion(str) {
  return /^\d+\.\d+\.\d+\.\d+$/.test(str);
}

/**
 * Compare two version strings, return >0 if b is newer
 */
function compareVersions(a, b) {
  const pa = a.split('.').map(Number);
  const pb = b.split('.').map(Number);
  for (let i = 0; i < 4; i++) {
    if (pa[i] !== pb[i]) return pb[i] - pa[i];
  }
  return 0;
}

/**
 * Read config.json from a version directory
 */
function readConfig(versionDir) {
  const configPath = path.join(versionDir, 'config.json');
  if (!fs.existsSync(configPath)) {
    console.error(`❌ Missing config.json in ${versionDir}`);
    process.exit(1);
  }

  try {
    const config = JSON.parse(fs.readFileSync(configPath, 'utf-8'));
    if (!config.install_type || !config.version) {
      console.error(`❌ Invalid config.json: missing "install_type" or "version"`);
      process.exit(1);
    }
    return config;
  } catch (err) {
    console.error(`❌ Invalid JSON in ${configPath}`);
    process.exit(1);
  }
}

/**
 * Locate an installer. `suffix` is "min"/"full"; null looks for the legacy
 * single installer (prettytext_<version>.exe).
 */
function findInstaller(versionDir, version, suffix) {
  const name = suffix
    ? `prettytext_${version}_${suffix}.exe`
    : `prettytext_${version}.exe`;
  const filePath = path.join(versionDir, name);
  return fs.existsSync(filePath) ? { path: filePath, name } : null;
}

/**
 * Build a package entry ({ url, md5, size }).
 */
function packageEntry(version, found) {
  const md5 = crypto.createHash('md5').update(fs.readFileSync(found.path)).digest('hex');
  return {
    url: `/download/${version}/${found.name}?md5=${md5}`,
    md5,
    size: fs.statSync(found.path).size,
  };
}

if (!fs.existsSync(releasesDir)) {
  console.error(`❌ Releases directory not found: ${releasesDir}`);
  process.exit(1);
}

const versions = fs.readdirSync(releasesDir).filter(dir => {
  return fs.statSync(path.join(releasesDir, dir)).isDirectory() && isValidVersion(dir);
});

if (versions.length === 0) {
  console.error('❌ No valid version directories found.');
  process.exit(1);
}

versions.sort(compareVersions); // Sort by version descending

// Group by install_type
const latestByType = { Zoom: null, Public: null };

for (const version of versions) {
  const versionDir = path.join(releasesDir, version);
  const config = readConfig(versionDir);

  if (!latestByType[config.install_type]) {
    latestByType[config.install_type] = { version, dir: versionDir };
  }

  if (latestByType.Zoom && latestByType.Public) break;
}

const finalResult = {};

for (const [installType, data] of Object.entries(latestByType)) {
  if (!data) continue;

  const noteFile = path.join(data.dir, `release-note_${data.version}.txt`);
  const releaseNotes = fs.existsSync(noteFile) ? fs.readFileSync(noteFile, 'utf-8') : '';

  // Include whichever packages this release provides (Public ships Min+Full,
  // Zoom ships Full only). Fall back to the legacy single installer.
  const legacy = findInstaller(data.dir, data.version, null);
  let minFile = findInstaller(data.dir, data.version, 'min');
  let fullFile = findInstaller(data.dir, data.version, 'full');
  if (!minFile && !fullFile) {
    minFile = legacy;
    fullFile = legacy;
  }
  if (!minFile && !fullFile) {
    console.error(`❌ Missing installer for ${installType} ${data.version}`);
    process.exit(1);
  }

  const entry = { version: data.version, installType, releaseNotes };
  if (minFile) entry.Min = packageEntry(data.version, minFile);
  if (fullFile) entry.Full = packageEntry(data.version, fullFile);

  // Legacy flat fields (older clients) point at Full when present, else Min.
  const primary = entry.Full || entry.Min;
  entry.url = primary.url;
  entry.md5 = primary.md5;

  finalResult[installType] = entry;
}

// Top-level so every install type shares it; clients read it from here.
finalResult['sync.server_url'] = SYNC_SERVER_URL;

fs.writeFileSync(latestJsonPath, JSON.stringify(finalResult, null, 2), 'utf-8');
console.log('✅ latest.json generated (Min/Full per install type, legacy fallback)');
