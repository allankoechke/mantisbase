migrate(function (app) {
    app.schemas.create({
        name: "users",
        type: "auth",
        fields: [
            { name: "name", type: "string", required: true },
            { name: "email", type: "string", required: true, unique: true },
            { name: "password", type: "password", required: true }
        ],
        rules: {
            list: { mode: "auth", expr: "" },
            get: { mode: "auth", expr: "" },
            add: { mode: "public", expr: "" },
            update: { mode: "auth", expr: "" },
            delete: { mode: "", expr: "" }
        }
    });
}, function (app) {
    app.schemas.drop("users");
});
