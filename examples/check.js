import * as counter from "app/counter"

function check(ok) {
    if (!ok) throw new Error("counter assertion failed")
}

function rejects(call) {
    try {
        call()
    } catch (e) {
        check(e instanceof TypeError)
        return
    }
    throw new Error("expected TypeError")
}

check(Object.keys(counter).sort().join(",") === "echo,formatCount,invert,lookup,metrics,mode,pack,query,rawId,read,scale,scores,store,unpack,unsafeId,unsignedCount,update")
check(counter.formatCount(3) === "Clicks 3")
check(counter.invert(false) && !counter.invert(true))
check(counter.echo("") === "")
check(counter.echo("\uFEFFx") === "\uFEFFx")
check(counter.echo("a\0\u{1f600}中") === "a\0\u{1f600}中")
check(counter.store(-2147483648) === undefined && counter.read() === -2147483648)
counter.store(2147483647)
for (const value of ["3", 3.5, 2147483648, -2147483649, true, null, NaN, Infinity])
    rejects(() => counter.store(value))
rejects(() => counter.store())
rejects(() => counter.store(1, 2))
rejects(() => counter.read(0))
rejects(() => counter.invert(1))
rejects(() => counter.echo(null))
rejects(() => counter.echo("\ud800"))
rejects(() => counter.echo("\udfff"))
check(counter.read() === 2147483647)

const entry = { label: "计数", mode: "On", score: null }
const list = { entries: [entry, { ...entry, score: -7 }], revision: 4294967295 }
const updated = counter.update(list, "Off")
check(updated.entries.length === 2 && updated.entries[0].mode === "Off")
check(updated.entries[0].score === null && updated.entries[1].score === -7)
check(updated.entries[0].label === "计数" && updated.revision === 4294967295)
check(entry.mode === "On" && counter.mode("On") === "On")
check(counter.scores([null, 1, -2]).join(",") === ",1,-2")
check(counter.unsignedCount(4294967295) === 4294967295)
let reads = 0
const readOnce = { ...entry, get score() { reads++; return 42 } }
check(counter.update({ entries: [readOnce], revision: 2 }, "On").entries[0].score === 42)
check(reads === 1)
const marker = {}
let thrown = null
try { counter.update({ get entries() { throw marker }, revision: 1 }, "On") }
catch (error) { thrown = error }
check(thrown === marker)
rejects(() => counter.update({ entries: [{ ...entry, score: undefined }], revision: 1 }, "On"))
rejects(() => counter.update({ entries: [{ ...entry, label: "\ud800" }], revision: 1 }, "On"))
rejects(() => counter.update({ entries: [], revision: -1 }, "Off"))
rejects(() => counter.update(list, "unknown"))
rejects(() => counter.update({}, "On"))
rejects(() => counter.mode(1))
rejects(() => counter.scores([2147483648]))
rejects(() => counter.scores([false]))
rejects(() => counter.scores("not an array"))
rejects(() => counter.unsignedCount(4294967296))
rejects(() => counter.unsignedCount(-1))

function failsAt(call, path) {
    try { call() } catch(error) {
        check(error instanceof TypeError && error.message.includes(path))
        return
    }
    throw new Error("expected " + path)
}

check(counter.lookup(7) === 7 && counter.rawId({value: 7}).value === 7)
check(counter.unpack(42) === 42 && counter.pack(42) === 42)
rejects(() => counter.rawId(7))
rejects(() => counter.lookup({value: 7}))
failsAt(() => counter.lookup(0), "app/counter.lookup(id): empty user id")
failsAt(() => counter.pack(13), "app/counter.pack(result): reserved user id")
counter.store(0)
let getters = 0
const query = { get owner() { getters++; return 17 }, related: [2, 3] }
const response = counter.query(query)
check(response.owner === 17 && response.related.join(",") === "2,3" && getters === 1)
check(counter.query({owner:null,related:[]}).owner === null)
failsAt(() => counter.query({owner: 2, related: [3, 0]}), "query(request).related[1]: empty user id")
failsAt(() => counter.query({owner: 2, related: [3, -1]}), "query(request).related[1]")
failsAt(() => counter.query({owner: 0, related: []}), "query(request).owner")
check(counter.read() === 2)
failsAt(() => counter.query({owner: null, related: [13]}), "query(result).related[0]: reserved user id")
check(counter.read() === 3)

const sample = {delta: -128, alpha: 255, offset: -32768, size: 65535, scale: 1.5, ratio: 2.25, ticks: -9007199254740991, bytes: 9007199254740991,
    channel: 127, mask: 255, position: 32767, count: 65535, x: -2147483648, y: 4294967295,
    weight: 0.5, time: 1.25}
const measured = counter.metrics(sample)
for (const key of Object.keys(sample)) check(measured[key] === sample[key])
for (const [key, number] of [["alpha",256], ["delta",-129], ["size",-1], ["offset",32768],
    ["ticks",-9007199254740992], ["bytes",-1], ["bytes",9007199254740992],
    ["weight",1e60], ["scale",1e60], ["scale",3.4028235e38], ["weight",-3.4028235e38],
    ["ratio",NaN], ["time",Infinity], ["x",1.25]])
    failsAt(() => counter.metrics({...sample, [key]: number}), "metrics(data)." + key)
check(counter.scale(0.5) === 1)
failsAt(() => counter.scale(NaN), "scale(input)")
failsAt(() => counter.scale(1e308), "scale(result)")
failsAt(() => counter.unsafeId(), "unsafeId(result)")
