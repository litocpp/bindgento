import { echo, formatCount, invert, read, store } from "app/counter"

const title: string = formatCount(read())
const echoed: string = echo(title)
const flag: boolean = invert(false)
const result: void = store(1)

// @ts-expect-error A string cannot be passed as an integer.
store("1")
// @ts-expect-error The module exports only selected functions.
import { hidden_count } from "app/counter"
// @ts-expect-error All parameters are required.
formatCount()

import { update, scores, unsignedCount, mode, type List, type Mode } from "app/counter"

const state: Mode = mode("On")
const items: List = update({ entries: [{ label: "ok", mode: state, score: null }], revision: 1 }, "Off")
const numbers: (number | null)[] = scores([null, unsignedCount(items.revision)])
// @ts-expect-error The score is nullable and required.
update({ entries: [{ label: "x", mode: state }], revision: 1 }, state)
// @ts-expect-error Unsupported enum values cannot cross the boundary.
mode("Standby")
// @ts-expect-error Array elements are checked.
scores([false])

import { lookup, rawId, query, pack, unpack, metrics, scale, type Metrics } from "app/counter"

const id: number = lookup(unpack(pack(4)))
const related: number[] = query({owner: null, related: [id]}).related
const original = rawId({value: 4})
const size: number = scale(original.value)
declare const samples: Metrics
const precision: number = metrics(samples).ratio
// @ts-expect-error Only the raw alias exposes the C++ member.
lookup(original)
// @ts-expect-error A required nullable field is still required.
query({related: []})
// @ts-expect-error Vector elements are converted individually.
query({owner: 1, related: [original]})
