import fs from 'node:fs';
import path from 'node:path';
import { redirectPage } from './site.mjs';
import { write } from './paths.mjs';

/** Old Doxygen guide pages and the new page each one should open. */
export const LEGACY_GUIDES = {
  docs_rest_api: 'api',
  docs_auth_api: 'auth',
  docs_cli: 'cmd',
  docs_cmd: 'cmd',
  docs_cpp_dev: 'cpp-dev-package',
  docs_docker: 'docker',
  docs_embedding: 'embedding',
  docs_file: 'files',
  docs_healthcheck: 'healthcheck',
  docs_setup: 'installation',
  docs_python: 'python',
  docs_query: 'query',
  docs_realtime: 'realtime',
  docs_rest_api_rules: 'rules',
  docs_schemas: 'schemas',
  docs_scripting: 'scripting',
  docs_sdk: 'sdk',
  docs_sys: 'sys',
  QuickStart_8md: 'quickstart',
  api_8md: 'api',
  auth_8md: 'auth',
  cmd_8md: 'cmd',
  'cpp-dev-package_8md': 'cpp-dev-package',
  docker_8md: 'docker',
  embedding_8md: 'embedding',
  files_8md: 'files',
  healthcheck_8md: 'healthcheck',
  installation_8md: 'installation',
  python_8md: 'python',
  rules_8md: 'rules',
  scripting_8md: 'scripting',
};

const GUIDE = (slug, latestBase) => `${latestBase}${slug ? slug + '/' : ''}`;

/** Write redirect pages for the old Doxygen addresses, plus a 404 page. */
export function writeRedirects(out, latestBase) {
  for (const [file, slug] of Object.entries(LEGACY_GUIDES)) {
    write(path.join(out, `${file}.html`), redirectPage(GUIDE(slug, latestBase)));
  }
  write(path.join(out, 'index.html'), redirectPage(latestBase));
  write(path.join(out, '404.html'), notFoundPage(latestBase));
}

function notFoundPage(latestBase) {
  const guides = JSON.stringify(LEGACY_GUIDES);
  return `<!doctype html>
<html lang="en"><head><meta charset="utf-8"><title>Page not found</title>
<meta name="robots" content="noindex">
<script>
(function () {
  var guides = ${guides};
  var file = decodeURIComponent(location.pathname.split('/').pop() || '');
  var id = file.replace(/\\.html$/, '');
  if (guides[id]) { location.replace(${JSON.stringify(latestBase)} + (guides[id] ? guides[id] + '/' : '') + location.hash); return; }
  if (/^(class|struct|union|namespace|files|annotated|hierarchy|classes|namespaces)[_a-z0-9]*(\\.html)?$/i.test(file) || /_8(h|hpp|cpp)(_source)?\\.html$/i.test(file) || /-members\\.html$/i.test(file)) {
    location.replace(${JSON.stringify(latestBase + 'cpp-api/')} + file + location.hash);
  }
})();
</script>
</head>
<body>
<p>This page was not found. <a href="${latestBase}">Go to the latest docs</a>.</p>
</body></html>
`;
}

export function hasRedirects(out) {
  return fs.existsSync(path.join(out, 'docs_rest_api.html')) && fs.existsSync(path.join(out, '404.html'));
}
