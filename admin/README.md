# MantisBase Admin

Svelte 5 + Vite admin dashboard served at `/mb`.

## Develop

Start a MantisBase server on port `7070`, then:

```bash
cd admin
npm install
npm run dev
```

Open `http://localhost:5173/mb/`. API calls to `/api` are proxied to the backend.

Override the backend with `MANTIS_PORT` or `MANTIS_PROXY_URL`. Set `MB_DEMO=1` to preview demo mode in the dev server.

## Build

```bash
cd admin
npm run build
```

The static files land in `admin/dist` and are embedded in the MantisBase binary.
