var base = "http://127.0.0.1:" + app.port + "/api/v1/health";
while (!workers.stopping()) {
    requests.get(base, { timeout: 200 });
}
