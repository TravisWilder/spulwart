// Builds the web app as a single HTML file (script and style embedded);
// scripts/gzip.mjs then compresses it for the firmware image.
import { defineConfig } from 'vite';
import { svelte } from '@sveltejs/vite-plugin-svelte';
import { viteSingleFile } from 'vite-plugin-singlefile';

export default defineConfig({
  plugins: [svelte(), viteSingleFile()],
  build: { target: 'es2020', outDir: 'dist', emptyOutDir: true, reportCompressedSize: false },
});
