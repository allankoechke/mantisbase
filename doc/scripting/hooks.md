---
title: Lifecycle hooks
description: Run JavaScript when the server starts or records change.
group: scripting
order: 270
label: Hooks
---

Define any of these functions in `main.mb.js`. A missing hook is ignored. An error inside a hook is printed and does not stop the server.

- `onServerStart()`: runs after scripts load, before the server listens.
- `onServerShutdown()`: runs after script workers are stopped and queued record hooks have run, and before the scripting engine is destroyed.
- `onRecordCreated(entity, recordId)`: runs after a record is created.
- `onRecordUpdated(entity, recordId)`: runs after a record is updated.

Record hooks are queued once the write is committed and run one at a time, in order, on a background thread. The write returns without waiting for its hook, so a slow hook does not delay the request and a failing hook does not undo the write. A hook has no request context, and the record may have changed or been deleted by the time the hook reads it.

Up to 10,000 events can wait in the queue. Further events are dropped with a warning in the log. On a clean shutdown, MantisBase runs the queued hooks before it closes the database. The queue is in memory, so pending hooks are lost if the process stops abruptly.

```js
function onServerStart() {
    console.log("scripts ready");
}

function onRecordCreated(entity, recordId) {
    console.log(entity + " " + recordId);
}
```
