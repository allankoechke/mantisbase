var base = "http://127.0.0.1:" + app.port + "/api/v1/health";
while (!workers.stopping()) {
    requests.get(base, { timeout: 200 });
    // Keep the worker alive without saturating the shared test server.
    var until = Date.now() + 25;
    while (Date.now() < until && !workers.stopping()) {
    }
}
