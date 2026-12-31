/* Files are stored separately from the stock engine and never enter JavaScript
   source. Enumerate each directory in the host provider's sorted order. */
#ifndef ZIRAN_DRIVER_WEB_ASSETS_H
#define ZIRAN_DRIVER_WEB_ASSETS_H

static void web_asset_tree(Driver *d, WasmBuffer *archive, const char *path,
                           const char *prefix) {
  char **names = NULL;
  int count = host_list(path, &names);
  if (count < 0) {
    zx_error("cannot list web assets: %s", path);
  }
  for (int i = 0; i < count; i++) {
    const char *file = driver_path(d, path, names[i]);
    const char *name = suffix(d, prefix, names[i]);
    HostFileInfo info;
    if (strpbrk(names[i], "/\\") || host_stat(file, 0, &info)) {
      zx_error("invalid web asset: %s", file);
    }
    if (info.kind == HOST_DIRECTORY) {
      const char *directory = suffix(d, name, "/");
      wasm_blob(archive, directory, strlen(directory));
      web_asset_tree(d, archive, file, directory);
    } else if (info.kind == HOST_FILE) {
      size_t size;
      const char *bytes = host_map_regular(file, &size);
      if (!bytes) {
        zx_error("cannot read web asset: %s", file);
      }
      wasm_blob(archive, name, strlen(name));
      wasm_blob(archive, bytes, size);
      host_unmap(bytes, size);
    } else {
      zx_error("unsupported web asset type: %s", file);
    }
    free(names[i]);
  }
  free(names);
}

static void web_assets(Driver *d, const char *scratch, const char *path,
                       WasmBuffer *script, int runner) {
  HostFileInfo info;
  if (!*path || host_stat(path, 0, &info) || info.kind != HOST_DIRECTORY) {
    zx_error("ZIRAN_WEB_ASSETS must name an application asset directory");
  }
  WasmBuffer archive = {0};
  static const char version[] = "zx-assets-v1";
  wasm_blob(&archive, version, sizeof version - 1);
  web_asset_tree(d, &archive, path, "");
  char digest[65];
  zx_sha256_hex((const char *)archive.bytes, archive.n, digest);
  static const char start[] =
      "import zxAssetFactory from './native-module.mjs';\nzxAssetFactory.zxAssets='";
  /* A pure ZX guest must not import the native module just to bind a digest. */
  static const char lazy[] = "const zxRunnerAssetDigest='";
  wasm_copy(script, runner ? lazy : start, runner ? sizeof lazy - 1 : sizeof start - 1);
  wasm_copy(script, digest, 64);
  wasm_copy(script, "';\n", 3);
  driver_publish(&(DriverOutput){driver_path(d, scratch, "assets.bin"),
                                 (const char *)archive.bytes, archive.n},
                 1);
  free(archive.bytes);
}
#endif
