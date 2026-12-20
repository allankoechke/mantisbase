var helper = require("./messaging-helper");

function call_func() {
    return helper.prefix() + "called";
}

function ClassDef() {
    this.ok = true;
}

module.exports = {
    call_func: call_func,
    ClassDef: ClassDef
};
