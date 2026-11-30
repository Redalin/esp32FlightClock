import test from "node:test";
import assert from "node:assert/strict";
import {
  buildManifest,
  createFlasherServer,
  groupReleasesByBranch,
  normalizeBranch,
  selectFirmwareAssets,
} from "./server.mjs";

const SAMPLE_RELEASES = [
  {
    tag_name: "v1.1.0",
    name: "Flight Clock v1.1.0",
    target_commitish: "main",
    prerelease: false,
    draft: false,
    published_at: "2026-11-30T01:00:00Z",
    html_url: "https://github.com/Redalin/esp32FlightClock/releases/tag/v1.1.0",
    body: "## Highlights\n- Added 2.1\" GC9B72 support",
    assets: [
      {
        name: "flightclock-v1.1.0-1.28-gc9a01-factory.bin",
        size: 1048576,
        browser_download_url: "https://example.com/128-factory.bin",
        url: "https://api.github.com/repos/Redalin/esp32FlightClock/releases/assets/10",
      },
      {
        name: "flightclock-v1.1.0-1.28-gc9a01-ota.bin",
        size: 950000,
        browser_download_url: "https://example.com/128-ota.bin",
        url: "https://api.github.com/repos/Redalin/esp32FlightClock/releases/assets/11",
      },
      {
        name: "flightclock-v1.1.0-2.1-gc9b72-factory.bin",
        size: 1060000,
        browser_download_url: "https://example.com/21-factory.bin",
        url: "https://api.github.com/repos/Redalin/esp32FlightClock/releases/assets/12",
      },
      {
        name: "flightclock-v1.1.0-2.1-gc9b72-ota.bin",
        size: 960000,
        browser_download_url: "https://example.com/21-ota.bin",
        url: "https://api.github.com/repos/Redalin/esp32FlightClock/releases/assets/13",
      },
      {
        name: "SHA256SUMS.txt",
        size: 320,
        browser_download_url: "https://example.com/SHA256SUMS.txt",
        url: "https://api.github.com/repos/Redalin/esp32FlightClock/releases/assets/14",
      },
    ],
  },
  {
    tag_name: "v1.0.9",
    name: "Flight Clock v1.0.9",
    target_commitish: "main",
    prerelease: false,
    draft: false,
    published_at: "2026-11-28T01:00:00Z",
    html_url: "https://github.com/Redalin/esp32FlightClock/releases/tag/v1.0.9",
    body: "Legacy single-screen release.",
    assets: [
      {
        name: "flightclock-v1.0.9-factory.bin",
        size: 1048576,
        browser_download_url: "https://example.com/factory.bin",
        url: "https://api.github.com/repos/Redalin/esp32FlightClock/releases/assets/1",
      },
      {
        name: "flightclock-v1.0.9-ota.bin",
        size: 950000,
        browser_download_url: "https://example.com/ota.bin",
        url: "https://api.github.com/repos/Redalin/esp32FlightClock/releases/assets/2",
      },
    ],
  },
  {
    tag_name: "v1.1.0-beta.12.abc1234",
    name: "Flight Clock v1.1.0-beta.12.abc1234",
    target_commitish: "beta",
    prerelease: true,
    draft: false,
    published_at: "2026-11-28T02:00:00Z",
    html_url: "https://github.com/Redalin/esp32FlightClock/releases/tag/v1.1.0-beta.12.abc1234",
    body: "Beta build for testing.",
    assets: [
      {
        name: "flightclock-v1.1.0-beta.12.abc1234-2.1-gc9b72-factory.bin",
        size: 1050000,
        browser_download_url: "https://example.com/beta-factory.bin",
        url: "https://api.github.com/repos/Redalin/esp32FlightClock/releases/assets/4",
      },
    ],
  },
  {
    tag_name: "v0.0.1-draft",
    draft: true,
    target_commitish: "main",
    assets: [],
  },
];

test("normalizeBranch maps commit SHAs to default branch", () => {
  assert.equal(normalizeBranch("main", "main"), "main");
  assert.equal(normalizeBranch("beta", "main"), "beta");
  assert.equal(
    normalizeBranch("0123456789abcdef0123456789abcdef01234567", "main"),
    "main"
  );
});

test("selectFirmwareAssets identifies both screen variants and legacy single-screen releases", () => {
  const dual = selectFirmwareAssets(SAMPLE_RELEASES[0].assets);
  assert.equal(dual.variants["1.28-gc9a01"].factoryAsset?.name, "flightclock-v1.1.0-1.28-gc9a01-factory.bin");
  assert.equal(dual.variants["1.28-gc9a01"].otaAsset?.name, "flightclock-v1.1.0-1.28-gc9a01-ota.bin");
  assert.equal(dual.variants["2.1-gc9b72"].factoryAsset?.name, "flightclock-v1.1.0-2.1-gc9b72-factory.bin");
  assert.equal(dual.variants["2.1-gc9b72"].otaAsset?.name, "flightclock-v1.1.0-2.1-gc9b72-ota.bin");
  assert.equal(dual.checksumAsset?.name, "SHA256SUMS.txt");

  const legacy = selectFirmwareAssets(SAMPLE_RELEASES[1].assets);
  assert.equal(legacy.variants["1.28-gc9a01"].factoryAsset?.name, "flightclock-v1.0.9-factory.bin");
  assert.equal(legacy.variants["2.1-gc9b72"].factoryAsset, null);
});

test("groupReleasesByBranch filters drafts and orders default branch first", () => {
  const grouped = groupReleasesByBranch(SAMPLE_RELEASES, "main");
  assert.deepEqual(grouped.branches, ["main", "beta"]);
  assert.equal(grouped.releasesByBranch.main.length, 2);
  assert.equal(grouped.releasesByBranch.beta.length, 1);
  assert.equal(grouped.releasesByTag.has("v0.0.1-draft"), false);
});

test("buildManifest creates screen-specific ESP32-C3 manifests", () => {
  const grouped = groupReleasesByBranch(SAMPLE_RELEASES, "main");
  const rel = grouped.releasesByTag.get("v1.1.0");

  const m128 = buildManifest(rel, "Flight Clock", "1.28-gc9a01");
  assert.equal(
    m128.builds[0].parts[0].path,
    "/api/firmware/v1.1.0/flightclock-v1.1.0-1.28-gc9a01-factory.bin"
  );

  const m21 = buildManifest(rel, "Flight Clock", "2.1-gc9b72");
  assert.equal(
    m21.builds[0].parts[0].path,
    "/api/firmware/v1.1.0/flightclock-v1.1.0-2.1-gc9b72-factory.bin"
  );
  assert.equal(m21.builds[0].chipFamily, "ESP32-C3");
  assert.equal(m21.builds[0].parts[0].offset, 0);
});

test("HTTP server serves health, releases with variants, and screen-specific manifests", async () => {
  const mockFetch = async () =>
    new Response(JSON.stringify(SAMPLE_RELEASES), {
      status: 200,
      headers: { "Content-Type": "application/json" },
    });

  const server = createFlasherServer({
    repo: "Redalin/esp32FlightClock",
    fetchImpl: mockFetch,
  });

  await new Promise((resolve) => server.listen(0, "127.0.0.1", resolve));
  const { port } = server.address();
  const base = `http://127.0.0.1:${port}`;

  try {
    const health = await fetch(`${base}/health`).then((r) => r.json());
    assert.equal(health.status, "ok");

    const releases = await fetch(`${base}/api/releases`).then((r) => r.json());
    assert.deepEqual(releases.branches, ["main", "beta"]);
    assert.equal(releases.screens.length, 2);
    assert.equal(releases.releasesByBranch.main[0].tag, "v1.1.0");
    assert.equal(releases.releasesByBranch.main[0]._rawAssets, undefined);
    assert.equal(releases.releasesByBranch.main[0].variants["2.1-gc9b72"].flashable, true);

    const manifest21 = await fetch(`${base}/api/manifest/v1.1.0?screen=2.1-gc9b72`).then((r) =>
      r.json()
    );
    assert.equal(
      manifest21.builds[0].parts[0].path,
      "/api/firmware/v1.1.0/flightclock-v1.1.0-2.1-gc9b72-factory.bin"
    );
  } finally {
    await new Promise((resolve) => server.close(resolve));
  }
});
