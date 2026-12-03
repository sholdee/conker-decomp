import { defineConfig } from 'vitest/config';
import preact from '@preact/preset-vite';
import { execSync } from 'node:child_process';

const commit = (() => {
  try {
    return execSync('git rev-parse HEAD').toString().trim();
  } catch {
    return 'master';
  }
})();

// base './' so the build works from any sub-path (GitHub Pages, a local static server).
export default defineConfig({
  base: './',
  plugins: [preact()],
  define: { __COMMIT__: JSON.stringify(commit) },
  worker: { format: 'es' },
  // license: the bundled packages' licence texts go to dist/licenses.md (THIRD_PARTY.md).
  build: {
    target: 'es2023',
    sourcemap: true,
    license: { fileName: 'licenses.md' },
    // comments.legal: keep /*! ... */ and @license notices in the bundle (src/ui/GitHubMark.tsx carries the Octicons MIT licence).
    rolldownOptions: { output: { comments: { legal: true } } },
  },
  test: {
    include: ['test/**/*.test.ts'],
    testTimeout: 120_000,
    // Each test worker loads every local ROM (64 MB each plus caches): keep RAM bounded.
    pool: 'forks',
    maxWorkers: 2,
  },
});
