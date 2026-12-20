# Changelog

## [Unreleased]

- Organize compiler stages into core, frontends, semantics, codegen, driver and
  tools; share one ordered source manifest and own the cache-retention helper.
- Separate allocation from diagnostics without changing their implementation.

- Extract compiler history from the SDK's `src/compiler` subtree, with a pinned
  SDK dependency and independent headless build and saved-image verification.
