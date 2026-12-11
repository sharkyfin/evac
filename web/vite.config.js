import { defineConfig } from 'vite';

export default defineConfig({
  publicDir: '../build/wasm/public',
  cacheDir: '../build/vite',
  build: {
    outDir: '../build/site',
    emptyOutDir: true,
  },
});
