app.router().addRoute("GET", "/api/v1/test/scripting/ping", function (req, res) {
    res.json(200, { pong: true, source: "test-script" });
});

app.router().addRoute("GET", "/api/v1/test/scripting/settings-count", function (req, res) {
    const row = app.db().query("SELECT COUNT(*) AS cnt FROM mb_store");
    const count = row && row.cnt !== undefined ? row.cnt : 0;
    res.json(200, { settings_count: count | 0 });
});

app.router().addRoute("GET", "/api/v1/test/scripting/mw-abort", function (req, res) {
    res.json(200, { reached: true });
}, function (req, res) {
    res.json(403, { error: "Access denied", data: undefined, status: 403 });
    return false;
});

app.router().addRoute("GET", "/api/v1/test/scripting/protected", function (req, res) {
    res.json(200, { protected: true });
}, middlewares.requireEntityAuth("test_users"));

// Per-method shorthand bindings (equivalent to addRoute with a fixed method).
app.router().get("/api/v1/test/scripting/shorthand-get", function (req, res) {
    res.json(200, { ok: true, method: "get" });
});

app.router().post("/api/v1/test/scripting/shorthand-post", function (req, res) {
    res.json(200, { ok: true, method: "post" });
});

app.router().put("/api/v1/test/scripting/shorthand-put", function (req, res) {
    res.json(200, { ok: true, method: "put" });
});

app.router().patch("/api/v1/test/scripting/shorthand-patch", function (req, res) {
    res.json(200, { ok: true, method: "patch" });
});

app.router()["delete"]("/api/v1/test/scripting/shorthand-delete", function (req, res) {
    res.json(200, { ok: true, method: "delete" });
});

// Path redirects (default 302 + permanent 301).
app.router().redirect("/api/v1/test/scripting/old-path", "/api/v1/test/scripting/shorthand-get");
app.router().redirect("/api/v1/test/scripting/old-permanent", "/api/v1/test/scripting/shorthand-get", 301);

app.logs().info("Hello World!")
console.log("MantisBase test scripting routes registered");

// db.query leases its own connection. Statements that must commit or roll back
// together go through db.queryOn on one session from db.session().
app.router().get("/api/v1/test/scripting/db", function (req, res) {
    const db = app.db();
    const sess = db.session();
    const connected = db.connected === true && sess.connected === true;
    const backend = sess.getBackendName();

    db.queryOn(sess, "CREATE TABLE IF NOT EXISTS mb_script_probe (id TEXT PRIMARY KEY, note TEXT)");
    db.queryOn(sess, "DELETE FROM mb_script_probe");

    sess.begin();
    db.queryOn(sess, "INSERT INTO mb_script_probe (id, note) VALUES (:id, :note)", {
        id: "keep",
        note: "committed"
    });
    const lastQuery = sess.getLastQuery();
    sess.commit();

    sess.begin();
    db.queryOn(sess, "INSERT INTO mb_script_probe (id, note) VALUES (:id, :note)", {
        id: "drop",
        note: "rolled-back"
    });
    sess.rollback();

    const kept = db.query("SELECT id, note FROM mb_script_probe WHERE id = :id", { id: "keep" });
    const dropped = db.query("SELECT id FROM mb_script_probe WHERE id = :id", { id: "drop" });
    db.queryOn(sess, "DROP TABLE IF EXISTS mb_script_probe");

    res.json(200, {
        connected: connected,
        backend: backend,
        committed: kept !== null && kept.note === "committed",
        rolledBack: dropped === null,
        lastQueryHasInsert: lastQuery.indexOf("INSERT") >= 0
    });
});

app.router().get("/api/v1/test/scripting/helpers", function (req, res) {
    const timeId = generateTimeBasedId();
    const readable = generateReadableTimeId();
    const shortId = generateShortId(8);
    const hashed = hashPassword("script-secret");
    const filename = sanitizeFilename("note.txt");

    app.logs().debug("scripting test");
    app.logs().trace("scripting test");
    app.logs().info("scripting test");
    app.logs().warn("scripting test");
    app.logs().error("scripting test");
    app.logs().critical("scripting test");

    res.json(200, {
        timeId: timeId.length > 0,
        readable: readable.length > 0,
        shortId: shortId.length === 8,
        env: getEnvOrDefault("MB_DISABLE_RATE_LIMIT", "0") === "1",
        password: verifyPassword("script-secret", hashed) === true,
        extension: isAllowedFileExtension(".txt") === true && isAllowedFileExtension(".exe") === false,
        contentType: safeContentType(".txt").length > 0 && safeContentType(".unknown") === "application/octet-stream",
        flag: strToBool("yes") === true && strToBool("no") === false,
        filename: filename.indexOf("note") >= 0,
        logged: true
    });
});

app.router().get("/api/v1/test/scripting/mailer", function (req, res) {
    const mailer = app.mailer();
    mailer.clearSentMessages();
    mailer.clearRateLimits();
    mailer.configure({
        host: "mock",
        port: 587,
        user: "mailer",
        password: "s3cret",
        from: "app@example.com",
        tls: true
    });

    const masked = mailer.config();
    mailer.configure({
        host: masked.host,
        port: masked.port,
        user: masked.user,
        password: masked.password,
        from: masked.from,
        tls: masked.tls
    });

    const sent = mailer.send("user@example.com", "Hello", "<p>Hello</p>", "Hello");
    const messages = mailer.sentMessages();
    const template = mailer.loadTemplate("login_otp.txt", {
        app_name: "Probe",
        otp: "123456",
        expires_minutes: "10"
    });
    const allowed = mailer.checkRateLimit("user@example.com", 5);
    const stillConfigured = mailer.isConfigured() === true;
    mailer.applySettings({
        smtp: {
            host: "mock",
            port: 2525,
            user: "mailer",
            password: "s3cret",
            from: "app@example.com",
            tls: false
        }
    });
    const applied = mailer.config();

    mailer.clearSentMessages();
    mailer.clearRateLimits();
    mailer.applySettings({});

    res.json(200, {
        configured: masked.host === "mock" && masked.password === "********" && masked.tls === true,
        maskKept: stillConfigured,
        sent: sent === true && messages.length === 1 && messages[0].subject === "Hello" && messages[0].text === "Hello",
        template: template.indexOf("123456") >= 0,
        allowed: allowed === true,
        appliedPort: applied.port === 2525 && applied.tls === false
    });
});

app.router().get("/api/v1/test/scripting/auth", function (req, res) {
    const auth = app.auth();
    const mailer = app.mailer();
    mailer.clearSentMessages();
    mailer.clearRateLimits();
    mailer.configure({
        host: "mock",
        port: 587,
        user: "mailer",
        password: "s3cret",
        from: "app@example.com",
        tls: false
    });

    const token = auth.createToken(JSON.stringify({ id: "script-user", entity: "mb_admins" }), 120);
    const verified = JSON.parse(auth.verifyToken(token));
    const timeout = auth.sessionTimeoutSeconds("mb_admins", 90);
    auth.rejectUnverifiedLogin("mb_admins", { id: "script-user", email_verified: false });
    const otp = auth.requestLoginOtp("mb_admins", "nobody@example.com");
    auth.notifyEmailVerification("mb_admins", "missing-user");
    const email = auth.requestEmailVerification("mb_admins", "nobody@example.com", "localhost");
    const reset = auth.requestPasswordReset("mb_admins", "nobody@example.com", "localhost");
    const quiet = mailer.sentMessages().length === 0;

    const keys = auth.apiKey();
    const created = keys.create("mb_admins", "script-user", "script token", ["auth:self"], "");
    const listed = keys.list("mb_admins", "script-user");
    const revoked = keys.revoke(created.id, "mb_admins", "script-user");
    const admin = keys.createAdmin("script-admin", "admin token", null, "");
    const admins = keys.listAdmin();
    const adminRevoked = keys.revokeAdmin(admin.id);

    const oauth = auth.oauth();
    const providers = oauth.listProviders();
    var hasGoogle = false;
    for (var i = 0; i < providers.length; i++) {
        if (providers[i].name === "google") hasGoogle = true;
    }
    const enabled = oauth.providers("mb_admins");
    const linked = oauth.linkedAccounts("mb_admins", "nobody");
    const unlinked = oauth.unlinkAccount("mb_admins", "nobody", "google");

    mailer.clearSentMessages();
    mailer.clearRateLimits();
    mailer.applySettings({});

    var listedCreated = false;
    for (var i = 0; i < listed.length; i++) {
        if (listed[i].id === created.id) listedCreated = true;
    }
    var listedAdmin = false;
    for (var i = 0; i < admins.length; i++) {
        if (admins[i].id === admin.id) listedAdmin = true;
    }

    res.json(200, {
        tokenVerified: verified.verified === true && verified.claims.id === "script-user",
        timeout: timeout >= 90,
        otpSent: otp.sent === true,
        emailSent: email.sent === true,
        resetSent: reset.sent === true,
        quiet: quiet,
        keyPrefix: created.key.indexOf("mb_sk_") === 0 && created.permissions[0] === "auth:self",
        keyListed: listedCreated && revoked === true,
        adminKey: admin.permissions.length === 0 && listedAdmin && adminRevoked === true,
        google: hasGoogle,
        providersArray: enabled.length >= 0 && linked.length === 0 && unlinked === false
    });
});

app.router().get("/api/v1/test/scripting/files", function (req, res) {
    const files = app.files();
    files.createDir("script_probe");
    const dir = files.dirPath("script_probe", false);
    const path = files.filePath("script_probe", "note.txt");
    const exists = files.fileExists("script_probe", "note.txt");
    const missing = files.getFilePath("script_probe", "note.txt");
    files.removeFiles("script_probe", ["note.txt"]);
    const removed = files.removeFile("script_probe", "note.txt");
    const base = files.baseDir();
    const canonical = files.canonicalPath(base);
    const inside = files.isCanonical(base);
    files.renameDir("script_probe", "script_probe_renamed");
    files.deleteDir("script_probe_renamed");

    const saved = files.saveCustom("note.txt", "hello custom", "script_owner");
    const listed = files.listCustom("script_owner");
    const customPath = files.getCustom(saved.filename);
    const customRemoved = files.removeCustom(saved.filename);

    res.json(200, {
        dir: dir.length > 0 && path.length > 0,
        exists: exists === false,
        missing: missing === "",
        removed: removed === false,
        canonical: canonical.length > 0 && inside === true,
        custom: saved.filename.length > 0 && listed.length === 1 && customPath.length > 0 && customRemoved === true
    });
});

app.router().get("/api/v1/test/scripting/realtime", function (req, res) {
    app.rt().addDbHooks("mb_admins");
    app.rt().notifyChange();
    app.router().broadcastChange(JSON.stringify({
        type: "update",
        entity: "mb_admins",
        row_id: "script",
        timestamp: "",
        new_data: { id: "script" }
    }));
    app.rt().dropDbHooks("mb_admins");
    res.json(200, { hooked: true });
});

// MB_DISABLE_ADMIN_ON_FIRST_BOOT is set by the test harness, so this gate blocks.
app.router().get("/api/v1/test/scripting/env-blocked", function (req, res) {
    res.json(200, { reached: true });
}, middlewares.envGate("MB_DISABLE_ADMIN_ON_FIRST_BOOT", true));

app.router().get("/api/v1/test/scripting/env-open", function (req, res) {
    res.json(200, { reached: true });
}, middlewares.envGate("MB_THIS_VAR_IS_UNSET", true));

// The harness sets MB_DISABLE_RATE_LIMIT=1, so the limiter lets the request through.
app.router().get("/api/v1/test/scripting/rate-limit", function (req, res) {
    res.json(200, { reached: true });
}, middlewares.rateLimit(1, 60, false));

app.router().get("/api/v1/test/scripting/require", function (req, res) {
    try {
        var ms = require("messaging");
        var inst = new ms.ClassDef();
        var greet = require("greeter");
        var missing = "";
        try {
            require("no-such-module");
        } catch (err) {
            missing = "" + err;
        }
        res.json(200, {
            called: ms.call_func() === "called",
            klass: inst.ok === true,
            greet: greet.hello() === "hi",
            cached: require("messaging") === ms,
            missing: missing.indexOf("Cannot find module") >= 0
        });
    } catch (err) {
        res.json(500, { error: "" + err });
    }
});

app.router().get("/api/v1/test/scripting/worker", function (req, res) {
    try {
        var worker = workers.run("worker-job.js");
        var joined = worker.join(15000);
        var failed = workers.run("worker-fail.js");
        var failJoined = failed.join(5000);
        var missing = "";
        var outside = "";
        try {
            workers.run("no-such-worker.js");
        } catch (err) {
            missing = "" + err;
        }
        try {
            workers.run("../CMakeLists.txt");
        } catch (err) {
            outside = "" + err;
        }
        res.json(200, {
            joined: joined === true && worker.running() === false && worker.error() === "",
            failed: failJoined === true && failed.error().indexOf("worker failed") >= 0,
            missing: missing.indexOf("Cannot find script") >= 0,
            outside: outside.indexOf("Cannot find script") >= 0,
            stopping: workers.stopping() === false,
            path: worker.path().indexOf("worker-job.js") >= 0,
            error: worker.error()
        });
    } catch (err) {
        res.json(500, { error: "" + err });
    }
});

app.router().get("/api/v1/test/scripting/worker-loop", function (req, res) {
    try {
        workers.run("worker-loop.js");
        res.json(200, { started: true, stopping: workers.stopping() === false });
    } catch (err) {
        res.json(500, { error: "" + err });
    }
});

app.router().get("/api/v1/test/scripting/http", function (req, res) {
    var base = "http://127.0.0.1:" + app.port;
    try {
        var fetched = requests.get(base + "/api/v1/health");
        // /api/v1/health accepts GET only. POST and upload still complete; 405 means the body was delivered.
        var posted = requests.post(base + "/api/v1/health", {
            json: { ping: true },
            headers: { "X-Script-Client": "mantis" }
        });
        var dir = app.dataDir;
        if (dir.charAt(dir.length - 1) !== "/")
            dir += "/";
        var path = dir + "script-http-health.txt";
        var saved = requests.download(base + "/api/v1/health", path);
        var uploaded = requests.upload(base + "/api/v1/health", path, {
            field: "file",
            filename: "health.txt",
            contentType: "text/plain"
        });
        var bad = requests.get("not-a-url");
        var removed = requests.del(base + "/api/v1/health");

        var ws = requests.webSocket("ws://127.0.0.1:" + app.port + "/api/v1/realtime/ws", { timeout: 5000 });
        var msg = ws.error() ? null : ws.receive(5000);
        ws.close();
        var welcome = msg && msg.type === "text" ? JSON.parse(msg.data) : null;

        var es = requests.eventSource(base + "/api/v1/realtime", { timeout: 5000 });
        var ev = es.error() ? null : es.next(5000);
        var streamError = es.error();
        es.close();
        var connected = ev && ev.event === "connected" ? JSON.parse(ev.data) : null;

        res.json(200, {
            fetched: fetched.ok === true && fetched.status === 200 && fetched.body.indexOf("OK") >= 0 && fetched.error === "",
            posted: posted.error === "" && posted.status === 405,
            saved: saved.ok === true && saved.bytes > 0 && saved.path === path,
            uploaded: uploaded.error === "" && uploaded.status === 405 && uploaded.sent > 0,
            badUrl: bad.ok === false && bad.error.length > 0,
            deleted: removed.error === "" && removed.status > 0,
            socket: welcome !== null && welcome.type === "connected" && welcome.client_id.indexOf("rt_ws_") === 0,
            stream: connected !== null && connected.client_id.indexOf("rt_sse_") === 0,
            errors: [
                fetched.error ? "fetch:" + fetched.error : "",
                posted.error ? "post:" + posted.error : "",
                saved.error ? "download:" + saved.error : "",
                uploaded.error ? "upload:" + uploaded.error + " status=" + uploaded.status : "",
                ws.error() ? "ws:" + ws.error() : "",
                streamError ? "sse:" + streamError : "",
                ev && ev.event !== "connected" ? "sse-event:" + ev.event : ""
            ].join(" ")
        });
    } catch (err) {
        res.json(500, { error: "" + err, fetched: false });
    }
});

app.router().get("/api/v1/test/scripting/entity-crud", function (req, res) {
    try {
        if (!app.hasEntity("js_entity_notes")) {
            res.json(500, { error: "js_entity_notes missing" });
            return;
        }
        const notes = app.entity("js_entity_notes");
        const created = notes.create({ title: "from-js" });
        const listed = notes.list({ fields: "id,title", sort: "title" });
        const page = notes.listPage({ pagination: { limit: 10 } });
        const read = notes.read(created.id);
        const updated = notes.update(created.id, { title: "from-js-updated" });
        const batched = notes.createMany([{ title: "batch-a" }, { title: "batch-b" }]);
        const patched = notes.updateMany([{ id: batched.items[0].data.id, title: "batch-a2" }]);
        const removed = notes.removeMany([created.id, batched.items[1].data.id]);
        notes.remove(batched.items[0].data.id);
        res.json(200, {
            created: created.title === "from-js" && !!created.id,
            listed: listed.length >= 1 && listed[0].title !== undefined,
            page: page.has_more === false && page.items.length >= 1,
            read: read && read.id === created.id,
            updated: updated.title === "from-js-updated",
            batched: batched.ok === 2,
            patched: patched.ok === 1 && patched.items[0].data.title === "batch-a2",
            removed: removed.ok === 2,
            missing: notes.read("missing-id") === null,
            has: app.hasEntity("js_entity_notes") === true && app.hasEntity("no_such_entity") === false
        });
    } catch (err) {
        res.json(500, { error: "" + err });
    }
});

app.router().post("/api/v1/test/scripting/request-helpers", function (req, res) {
    try {
        const body = req.json();
        res.json(200, {
            title: body.title,
            guest: req.isGuest(),
            bearer: req.bearerToken().length > 0,
            cookie: req.cookie("mb_token").length >= 0
        });
    } catch (err) {
        res.json(400, { error: "" + err });
    }
});

app.router().post("/api/v1/test/scripting/channels", function (req, res) {
    try {
        const created = app.rt().createChannel({ name: "js_chan", publish: "auth", subscribe: "auth" });
        const published = app.rt().publishChannel("js_chan", { msg: "hi" });
        const deleted = app.rt().deleteChannel("js_chan");
        res.json(200, {
            created: created.name === "js_chan",
            published: published.topic === "ch:js_chan",
            deleted: deleted.name === "js_chan"
        });
    } catch (err) {
        res.json(500, { error: "" + err, guest: req.isGuest() });
    }
});

app.router().get("/api/v1/test/scripting/name-sqid", function (req, res) {
    const encoded = utils.encodeNameSqid("posts");
    res.json(200, {
        encoded: encoded,
        decoded: utils.decodeNameSqid(encoded),
        invalid: utils.decodeNameSqid("not-a-sqid"),
        min_length: encoded.length >= 8
    });
});

// Concurrency: a blocked call lets other scripted routes run.
var concurrency = { waiting: false, done: false, worker: null };
var concurrencyBase = "/api/v1/test/scripting/concurrent";

app.router().get(concurrencyBase + "/self", function (req, res) {
    var inner = requests.get("http://127.0.0.1:" + app.port + "/api/v1/test/scripting/ping", { timeout: 5000 });
    res.json(200, { status: inner.status, error: inner.error });
});

app.router().get(concurrencyBase + "/reset", function (req, res) {
    concurrency = { waiting: false, done: false, worker: null };
    res.json(200, {});
});

app.router().get(concurrencyBase + "/state", function (req, res) {
    res.json(200, { waiting: concurrency.waiting, done: concurrency.done });
});

app.router().get(concurrencyBase + "/release", function (req, res) {
    concurrency.worker.stop();
    res.json(200, {});
});

app.router().get(concurrencyBase + "/wait", function (req, res) {
    var mode = req.getQueryParam("mode");
    concurrency = { waiting: true, done: false, worker: null };
    try {
        req.set("marker", { mode: mode });
        if (mode === "query") {
            app.db().query("UPDATE js_concurrent SET title = 'query'");
        } else if (mode === "entity") {
            app.entity("js_concurrent").create({ title: "entity" });
        } else {
            concurrency.worker = workers.run("worker-loop.js");
            concurrency.worker.join(8000);
        }
        concurrency.done = true;
        var caught = false;
        try {
            app.db().query("SELECT * FROM js_no_such_table");
        } catch (err) {
            caught = true;
        }
        res.json(200, { marker: req.get("marker").mode, caught: caught });
    } catch (err) {
        concurrency.done = true;
        res.json(500, { error: "" + err });
    }
});

app.router().get(concurrencyBase + "/throw", function (req, res) {
    app.db().query("SELECT 1 AS one");
    throw new Error("after a released call");
}, function (req, res) {
    app.db().query("SELECT 1 AS one");
    return true;
});

// Record hooks, limited to one entity because the server is shared.
var hookEvents = [];
var hookGate = null;

function recordHook(kind, entity, recordId) {
    if (entity !== "js_hook_notes")
        return;
    var notes = app.entity("js_hook_notes");
    var record = notes.read(recordId);
    hookEvents.push({ kind: kind, id: recordId, title: record ? record.title : "" });
    if (hookGate !== null) {
        hookGate.join(8000);
        hookGate = null;
    }
    if (record && record.title === "throw")
        throw new Error("hook failed");
}

function onRecordCreated(entity, recordId) {
    recordHook("created", entity, recordId);
}

function onRecordUpdated(entity, recordId) {
    recordHook("updated", entity, recordId);
}

app.router().get("/api/v1/test/scripting/hooks/hold", function (req, res) {
    hookEvents = [];
    hookGate = workers.run("worker-loop.js");
    concurrency.worker = hookGate;
    res.json(200, { held: true });
});

app.router().get("/api/v1/test/scripting/hooks", function (req, res) {
    res.json(200, { events: hookEvents });
});

// Kept across requests. The handle must stay valid after the request that
// created it has finished and its thread has exited.
var keptEntity = null;

app.router().get("/api/v1/test/scripting/entity-keep", function (req, res) {
    keptEntity = app.entity("js_keep_notes");
    res.json(200, { name: keptEntity.name });
});

app.router().get("/api/v1/test/scripting/entity-kept", function (req, res) {
    if (!keptEntity) {
        res.json(500, { error: "no kept entity" });
        return;
    }
    res.json(200, { name: keptEntity.name, id: keptEntity.id });
});
