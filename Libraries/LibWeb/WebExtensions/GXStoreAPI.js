// The API that the Opera GX store expects of Opera GX, for its pages at https://store.gx.me, so that its buttons install,
// enable and remove GX mods in Ladybird. It runs in a store page before any script of the page, and builds what the
// store looks for: chrome.addonsPrivate, chrome.management, window.opr.operaBrowserPrivate, and the "Opera GX" brand in
// navigator.userAgentData.
//
// It runs in the same realm as the store's own scripts, which can therefore change what it builds. That breaks only
// the store page itself, as the Hub checks everything that the page sends it: it acts on GX mods only, and installs
// one only once the user accepts it. As ExtensionAPI.js does, it keeps the built-in functions that it uses from before
// they can change, and uses no iterators, spread or destructuring of arrays.
(function (send, reply, setHandler, bootstrapJSON, globalObject) {
    "use strict";

    const ErrorConstructor = Error;
    const JSONParse = JSON.parse;
    const JSONStringify = JSON.stringify;
    const MapConstructor = Map;
    const MapPrototypeDelete = Map.prototype.delete;
    const MapPrototypeForEach = Map.prototype.forEach;
    const MapPrototypeGet = Map.prototype.get;
    const MapPrototypeHas = Map.prototype.has;
    const MapPrototypeSet = Map.prototype.set;
    const ObjectDefineProperty = Object.defineProperty;
    const ObjectFreeze = Object.freeze;
    const ObjectPrototypeHasOwnProperty = Object.prototype.hasOwnProperty;
    const PromiseConstructor = Promise;
    const PromisePrototypeThen = Promise.prototype.then;
    const ReflectApply = Reflect.apply;
    const TypeErrorConstructor = TypeError;
    const queueMicrotaskFunction = queueMicrotask;
    const consoleError = console.error;
    const windowConfirm = globalObject.confirm;

    function call(method, thisValue) {
        const args = [];
        for (let i = 2; i < arguments.length; ++i) args[i - 2] = arguments[i];
        return ReflectApply(method, thisValue, args);
    }

    // Requests that wait for their response, by ID.
    const pendingRequests = new MapConstructor();

    function request(functionName, args) {
        return new PromiseConstructor((resolve, reject) => {
            const requestId = send("gxStore", functionName, JSONStringify(args));
            if (requestId === 0) {
                reject(new ErrorConstructor("The store API stopped working"));
                return;
            }
            call(MapPrototypeSet, pendingRequests, requestId, { resolve, reject });
        });
    }

    function settleRequest(requestId, error, resultJSON) {
        const pendingRequest = call(MapPrototypeGet, pendingRequests, requestId);
        if (pendingRequest === undefined) return;
        call(MapPrototypeDelete, pendingRequests, requestId);
        if (error !== null) pendingRequest.reject(new ErrorConstructor(error));
        else pendingRequest.resolve(resultJSON === null ? undefined : JSONParse(resultJSON));
    }

    // https://developer.chrome.com/docs/extensions/reference/api/runtime#property-lastError
    // The error of the call whose callback runs, which is set only while it runs.
    let lastError;

    function runCallback(callback, error, args) {
        if (typeof callback !== "function") {
            if (error !== undefined) call(consoleError, console, `Unchecked runtime.lastError: ${error.message}`);
            return;
        }
        lastError = error;
        try {
            ReflectApply(callback, undefined, args);
        } finally {
            lastError = undefined;
        }
    }

    // Settles the promise of a call, and runs its callback, if it has one, with the result or with lastError set. A
    // call with a callback gives no promise, as in Chromium.
    function complete(promise, callback) {
        if (typeof callback !== "function") return promise;
        call(
            PromisePrototypeThen,
            promise,
            result => runCallback(callback, undefined, result === undefined ? [] : [result]),
            error => runCallback(callback, { message: error.message }, [])
        );
        return undefined;
    }

    function checkId(id) {
        if (typeof id !== "string") throw new TypeErrorConstructor("The ID must be a string");
    }

    // An event of the API, whose listeners run in the order they were added.
    function makeEvent() {
        const listeners = new MapConstructor();
        return {
            dispatch(argument) {
                const snapshot = new MapConstructor();
                call(MapPrototypeForEach, listeners, (value, listener) => call(MapPrototypeSet, snapshot, listener, true));
                call(MapPrototypeForEach, snapshot, (value, listener) => {
                    // NB: A listener that throws keeps no other from running, but is reported.
                    try {
                        ReflectApply(listener, undefined, [argument]);
                    } catch (error) {
                        queueMicrotaskFunction(() => {
                            throw error;
                        });
                    }
                });
            },
            event: ObjectFreeze({
                addListener(listener) {
                    if (typeof listener !== "function")
                        throw new TypeErrorConstructor("The listener must be a function");
                    call(MapPrototypeSet, listeners, listener, true);
                },
                removeListener(listener) {
                    call(MapPrototypeDelete, listeners, listener);
                },
                hasListener(listener) {
                    return call(MapPrototypeHas, listeners, listener);
                },
                hasListeners() {
                    return listeners.size !== 0;
                },
            }),
        };
    }

    const events = new MapConstructor();
    for (const name of ["onInstalled", "onUninstalled", "onEnabled", "onDisabled"])
        call(MapPrototypeSet, events, "management." + name, makeEvent());
    const event = name => call(MapPrototypeGet, events, "management." + name).event;

    setHandler((kind, id, text, json) => {
        if (kind === "response") {
            settleRequest(id, text, json);
            return;
        }
        if (kind !== "event") return;
        const managementEvent = call(MapPrototypeGet, events, text);
        if (managementEvent !== undefined) managementEvent.dispatch(JSONParse(json));
    });

    // https://developer.chrome.com/docs/extensions/reference/api/management
    // NB: Only what the store uses, which only tells of GX mods.
    const management = ObjectFreeze({
        get(id, callback) {
            checkId(id);
            return complete(request("get", [id]), callback);
        },
        setEnabled(id, enabled, callback) {
            checkId(id);
            if (typeof enabled !== "boolean") throw new TypeErrorConstructor("enabled must be a boolean");
            return complete(request("setEnabled", [id, enabled]), callback);
        },
        uninstall(id, options, callback) {
            checkId(id);
            if (typeof options === "function") {
                callback = options;
                options = undefined;
            }
            // NB: The user is always asked before a mod is removed for the store, whatever the options say.
            const removal = call(PromisePrototypeThen, request("get", [id]), info => {
                if (!ReflectApply(windowConfirm, globalObject, [`Remove the mod “${info.name}”?`]))
                    throw new ErrorConstructor("User cancelled uninstall");
                return request("uninstall", [id]);
            });
            return complete(removal, callback);
        },
        onInstalled: event("onInstalled"),
        onUninstalled: event("onUninstalled"),
        onEnabled: event("onEnabled"),
        onDisabled: event("onDisabled"),
    });

    // The private API that the store installs mods with in Opera GX.
    const addonsPrivate = ObjectFreeze({
        installWithOptions(options, callback) {
            const id = options !== null && typeof options === "object" ? options.id : undefined;
            checkId(id);
            const promise = request("install", [id]);
            // NB: The store learns of the outcome from its callback only, which gets no arguments.
            call(
                PromisePrototypeThen,
                promise,
                () => runCallback(callback, undefined, []),
                error => runCallback(callback, { message: error.message }, [])
            );
        },
    });

    const runtime = ObjectFreeze({
        get lastError() {
            return lastError;
        },
    });

    // NB: The store tells Opera GX apart by this object, of which it uses nothing on the desktop.
    const operaBrowserPrivate = ObjectFreeze({});

    function define(object, name, value) {
        if (call(ObjectPrototypeHasOwnProperty, object, name)) return;
        ObjectDefineProperty(object, name, { value, writable: true, enumerable: false, configurable: true });
    }

    let chrome = globalObject.chrome;
    if (chrome === null || (typeof chrome !== "object" && typeof chrome !== "function")) {
        chrome = {};
        define(globalObject, "chrome", chrome);
    }
    define(chrome, "management", management);
    define(chrome, "addonsPrivate", addonsPrivate);
    define(chrome, "runtime", runtime);

    // https://wicg.github.io/ua-client-hints/#navigatoruadata
    // NB: The store shows its install button on the desktop only to a browser that names "Opera GX" among the brands
    //     of User-Agent Client Hints, which Ladybird has none of otherwise. Only the store's pages are told this, and
    //     only what the store reads.
    const navigatorObject = globalObject.navigator;
    if (navigatorObject !== null && typeof navigatorObject === "object" && navigatorObject.userAgentData === undefined) {
        const brands = ObjectFreeze([ObjectFreeze({ brand: "Opera GX", version: "1" })]);
        define(
            navigatorObject,
            "userAgentData",
            ObjectFreeze({
                brands,
                mobile: false,
                platform: "",
                toJSON() {
                    return { brands, mobile: false, platform: "" };
                },
            })
        );
    }

    let opr = globalObject.opr;
    if (opr === null || (typeof opr !== "object" && typeof opr !== "function")) {
        opr = {};
        define(globalObject, "opr", opr);
    }
    define(opr, "operaBrowserPrivate", operaBrowserPrivate);
});
