var ms = require("messaging");
var dir = app.dataDir;
if (dir.charAt(dir.length - 1) !== "/")
    dir += "/";
var path = dir + "script-worker.txt";
var saved = requests.download("http://127.0.0.1:" + app.port + "/api/v1/health", path);
if (!saved.ok || ms.call_func() !== "called")
    throw new Error("worker job failed: " + saved.error);
