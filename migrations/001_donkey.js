migrate(function (app) {
    app.schemas.drop("donkey");
}, function (app) {
    app.schemas.create({
    "has_api": true,
    "name": "donkey",
    "rules": {
        "add": {
            "expr": "",
            "mode": ""
        },
        "delete": {
            "expr": "",
            "mode": ""
        },
        "get": {
            "expr": "",
            "mode": "public"
        },
        "list": {
            "expr": "",
            "mode": "public"
        },
        "update": {
            "expr": "",
            "mode": ""
        }
    },
    "system": false,
    "type": "view",
    "view_query": "SELECT * FROM posts"
});
});
