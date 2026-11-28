// Menyajikan hasil build React Vite dari folder dist/ dan meneruskan request
// /api/*, /events, serta /graph.bin ke backend Go pada port 5194.

const http = require('http');
const fs = require('fs');
const path = require('path');
const url = require('url');

const PORT = parseInt(process.env.PORT || '5193', 10);
const HOST = process.env.HOST || '0.0.0.0';
const BACKEND_TARGET = process.env.BACKEND_TARGET || 'http://127.0.0.1:5194';
const distDir = path.resolve(__dirname, 'dist');

const backendUrlObj = url.parse(BACKEND_TARGET);
const BACKEND_HOST = backendUrlObj.hostname || '127.0.0.1';
const BACKEND_PORT = parseInt(backendUrlObj.port || '5194', 10);

const MIME_TYPES = {
  '.html': 'text/html; charset=utf-8',
  '.js': 'application/javascript; charset=utf-8',
  '.mjs': 'application/javascript; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.png': 'image/png',
  '.jpg': 'image/jpeg',
  '.jpeg': 'image/jpeg',
  '.gif': 'image/gif',
  '.svg': 'image/svg+xml',
  '.ico': 'image/x-icon',
  '.webp': 'image/webp',
  '.txt': 'text/plain; charset=utf-8',
  '.woff': 'font/woff',
  '.woff2': 'font/woff2',
  '.ttf': 'font/ttf',
};

// Meneruskan request ke backend Go pada port 5194
function proxyToBackend(req, res) {
  const reqHeaders = { ...req.headers };
  // Menyesuaikan header Host dengan alamat backend
  reqHeaders['host'] = `${BACKEND_HOST}:${BACKEND_PORT}`;
  reqHeaders['x-forwarded-for'] = req.headers['x-forwarded-for'] || req.socket.remoteAddress;
  reqHeaders['x-forwarded-proto'] = req.headers['x-forwarded-proto'] || 'https';

  const options = {
    hostname: BACKEND_HOST,
    port: BACKEND_PORT,
    path: req.url,
    method: req.method,
    headers: reqHeaders,
  };

  const proxyReq = http.request(options, (proxyRes) => {
    res.writeHead(proxyRes.statusCode, proxyRes.headers);
    proxyRes.pipe(res);
  });

  proxyReq.on('error', (err) => {
    console.error(`[Frontend Proxy error] ${req.method} ${req.url}:`, err.message);
    if (!res.headersSent) {
      res.writeHead(502, { 'Content-Type': 'application/json; charset=utf-8' });
      res.end(JSON.stringify({
        error: 'gateway (adam-backend) offline atau gagal dihubungi di port 5194',
        details: err.message,
      }));
    }
  });

  // Body diteruskan hanya untuk method dengan payload
  // request ditutup untuk method tanpa payload
  if (['POST', 'PUT', 'PATCH'].includes(req.method.toUpperCase())) {
    req.pipe(proxyReq);
  } else {
    proxyReq.end();
  }
}

const server = http.createServer((req, res) => {
  const parsedUrl = url.parse(req.url || '/', true);
  const pathname = decodeURIComponent(parsedUrl.pathname || '/');

  // request API, SSE (/events), dan graph biner
  // Diteruskan langsung ke backend Go pada port 5194
  if (
    pathname.startsWith('/api/') ||
    pathname === '/events' ||
    pathname.startsWith('/events/') ||
    pathname === '/graph.bin' ||
    pathname === '/healthz' ||
    pathname === '/save'
  ) {
    proxyToBackend(req, res);
    return;
  }

  // Berkas statis frontend
  // Mencegah directory traversal pada path berkas
  const safePath = path.normalize(pathname).replace(/^(\.\.[\/\\])+/, '');
  const filePath = path.join(distDir, safePath);

  // Folder dist belum tersedia
  if (!fs.existsSync(distDir)) {
    res.writeHead(503, { 'Content-Type': 'text/html; charset=utf-8' });
    res.end(`
      <div style="font-family:sans-serif;padding:40px;text-align:center;background:#090d16;color:#f8fafc;min-height:100vh;">
        <h2 style="color:#06b6d4;">Frontend tidak tersedia</h2>
        <p>Folder <code>dist/</code> belum ditemukan.</p>
        <p>Proses build frontend belum dijalankan.</p>
      </div>
    `);
    return;
  }

  // Memeriksa berkas fisik yang diminta
  fs.stat(filePath, (err, stats) => {
    let targetFile = filePath;

    if (!err && stats.isDirectory()) {
      targetFile = path.join(filePath, 'index.html');
    }

    // Berkas fisik ditemukan
    if (!err && fs.existsSync(targetFile) && fs.statSync(targetFile).isFile()) {
      const ext = path.extname(targetFile).toLowerCase();
      const contentType = MIME_TYPES[ext] || 'application/octet-stream';

      // Aset dengan hash disimpan dalam cache selama satu tahun, index.html tidak
      const isHashedAsset = targetFile.includes('assets');
      const cacheControl = isHashedAsset
        ? 'public, max-age=31536000, immutable'
        : 'no-cache';

      res.writeHead(200, {
        'Content-Type': contentType,
        'Cache-Control': cacheControl,
        'X-Content-Type-Options': 'nosniff',
      });

      fs.createReadStream(targetFile).pipe(res);
      return;
    }

    // Fallback SPA: index.html disajikan untuk seluruh path klien
    const indexFile = path.join(distDir, 'index.html');
    if (fs.existsSync(indexFile)) {
      res.writeHead(200, {
        'Content-Type': 'text/html; charset=utf-8',
        'Cache-Control': 'no-cache',
        'X-Content-Type-Options': 'nosniff',
      });
      fs.createReadStream(indexFile).pipe(res);
      return;
    }

    // Berkas tidak ditemukan
    res.writeHead(404, { 'Content-Type': 'text/plain; charset=utf-8' });
    res.end('404 Not Found - Project ADAM');
  });
});

server.listen(PORT, HOST, () => {
  console.log(`Frontend produksi aktif`);
  console.log(`URL Frontend:  http://${HOST}:${PORT}`);
  console.log(`Target gateway: ${BACKEND_TARGET}`);
  console.log('Mode: produksi');
  console.log(`Folder Dist:   ${distDir}`);
});
