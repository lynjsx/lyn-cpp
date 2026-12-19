/*! lyn-cpp | MIT | What markup means in the browser, for code made by src/lynpp_component.cpp.
 * src/lyn_ops.c works out the same markup on the server: change both. */
(function (g) {
  "use strict";
  function nul(v) { return v === undefined || v === null; }
  function php() { return g.__pe && g.__pe.php; }
  function raw(v) { return v; }

  function x(v) { /* between tags */
    if (nul(v) || typeof v === "boolean") return "";
    if (Array.isArray(v)) return v.map(x).join("");
    return String(v);
  }
  function a(v) { /* in an attribute */
    return nul(v) || v === false ? null : v === true ? true : String(v);
  }
  function t(v) { return v === undefined ? "undefined" : String(v); } /* in `text ${v}` */

  function units(v) { return typeof v === "string" ? v.length : 0; }
  function truthy(v) {
    if (nul(v) || v === false || v === 0 || v !== v || v === "" || v === "0" || v === "false") return false;
    return typeof v !== "object" || (Array.isArray(v) ? v.length : keys(v).length) > 0;
  }
  function int(v) {
    if (typeof v === "boolean") return v ? 1 : 0;
    if (typeof v === "number") return Math.trunc(v) || 0;
    var m = typeof v === "string" && /^\s*([+-]?\d+)/.exec(v);
    return m ? Number(m[1]) : 0;
  }
  function dbl(v) {
    if (typeof v === "boolean") return v ? 1 : 0;
    if (typeof v === "number") return v;
    var n = typeof v === "string" ? parseFloat(v) : 0;
    return n !== n ? 0 : n;
  }
  function as(type, v, other) { /* lyn_as_int(v, other) and (int)v of C */
    switch (type) {
      case "str": return typeof v === "string" ? v : other;
      case "int": return nul(v) ? other : int(v);
      case "double": return nul(v) ? other : dbl(v);
      case "bool": return nul(v) ? other : truthy(v);
      case "trunc": return Math.trunc(Number(v));
      case "units": return units(v);
      case "first": return typeof v === "string" ? v.charAt(0) : "";
      default: return !!v;
    }
  }

  function keys(o) {
    if (Array.isArray(o)) return Object.keys(o);
    var p = php();
    return o && typeof o === "object" ? (p && p.ownKeys ? p.ownKeys(o) : Object.keys(o)) : [];
  }
  function values(o) { return keys(o).map(function (k) { return o[k]; }); }
  function entries(o) { return keys(o).map(function (k) { return [k, o[k]]; }); }
  function sort(l, f) { return Array.isArray(l) ? l.slice().sort(f) : undefined; }
  function reverse(l) { return Array.isArray(l) ? l.slice().reverse() : undefined; }

  function fmtMoney(v, sign) {
    var n = Number(v);
    if (!isFinite(n)) n = 0;
    var s = Math.abs(n).toFixed(2), neg = n < 0 && /[1-9]/.test(s), dot = s.indexOf(".");
    return (neg ? "-" : "") + (sign === undefined ? "$" : String(sign)) + s.slice(0, dot).replace(/\B(?=(\d{3})+$)/g, ",") + s.slice(dot);
  }
  function fmtPhp(v) { return fmtMoney(v, "\u20b1"); }

  var defs = Object.create(null);
  var lyn = g.__lyn;
  if (lyn && !lyn.__c) { /* remembers each component, for vary() */
    var reg = lyn.register;
    lyn.__c = true;
    lyn.register = function (name, def) { defs[name] = def; return reg.call(lyn, name, def); };
  }
  /* the same component in a page that has no use for some of its contexts */
  function vary(name, as_, without) {
    var d = defs[name];
    if (!d) return;
    var c = {};
    without = without.split(",");
    Object.keys(d.context || {}).forEach(function (k) { if (without.indexOf(k) < 0) c[k] = d.context[k]; });
    g.__lyn.register(as_, Object.assign({}, d, { context: Object.keys(c).length ? c : undefined }));
  }

  g.__lc = {
    x: x, a: a, t: t, as: as, raw: raw, sort: sort, reverse: reverse, keys: keys, values: values, entries: entries, fmtMoney: fmtMoney, fmtPhp: fmtPhp, vary: vary,
    title: function (v) { document.title = x(v); },
    redirect: function (u) { g.__lyn.navigate(String(u)); }
  };
})(typeof window !== "undefined" ? window : globalThis);

/* What C++ means in the browser. Code made by src/lynpp_component.cpp calls this as $c. A kind is one letter for a type:
 * i l u U whole numbers of 32 and 64 bits (u: unsigned), b bool, d double, s text, c char, j Json, a list, e set, m map,
 * M map with numbers as keys, o optional or pointer, t iterator, p pair, v struct. include/lyn/lyn.hpp and the standard
 * library do the same on the server: tests/test_same_on_both_sides.mjs compares them. */
(function (g) {
  "use strict";
  var $c = g.__lc, NPOS = Math.pow(2, 64), NONE = Object.freeze({}), enc = new TextEncoder(), dec = new TextDecoder();
  function php() { return g.__pe.php; }
  function nul(v) { return v === undefined || v === null; }
  function isList(v) { return Array.isArray(v) || (typeof FileList !== "undefined" && v instanceof FileList); }
  function plain(v) { if (!v || typeof v !== "object" || v instanceof It || Array.isArray(v)) return false; var p = Object.getPrototypeOf(v); return p === Object.prototype || p === null; }
  function keys(o) { return plain(o) ? php().ownKeys(o) : []; }
  function has(o, k) { return plain(o) && Object.prototype.hasOwnProperty.call(o, k); }
  function put(o, k, v) { php().setKey(o, String(k), v); }
  function obj() { return {}; }
  function copy(v) {
    if (Array.isArray(v)) return v.map(copy);
    if (!plain(v) || v === NONE) return v;
    var o = {};
    keys(v).forEach(function (k) { put(o, k, copy(v[k])); });
    return o;
  }

  /* ---- text: C++ counts bytes ---- */
  function ascii(s) { return !/[^\x00-\x7f]/.test(s); }
  function bytes(s) { return ascii(s) ? s : Array.from(enc.encode(s), function (b) { return String.fromCharCode(b); }).join(""); }
  function text(b) { return ascii(b) ? b : dec.decode(Uint8Array.from(b, function (x) { return x.charCodeAt(0); })); }
  function code(c) { return typeof c === "string" ? c.charCodeAt(0) || 0 : Number(c); }
  function s(v) { return nul(v) ? "" : String(v); }

  /* ---- numbers ---- */
  function wrap(bits, signed, v) { var b = BigInt(Math.trunc(v)); return Number(signed ? BigInt.asIntN(bits, b) : BigInt.asUintN(bits, b)); }
  function to(k, v, from) {
    if (v === NONE) return zero(k);
    if (k === "d" || k === "i" || k === "l" || k === "u" || k === "U") {
      if (v instanceof It) return v;
      v = typeof v === "string" ? code(v) : Number(v);
      if (k === "d") return v;
      if (v === NPOS) return k === "U" ? v : k === "u" ? 4294967295 : -1;
      if (!isFinite(v)) return 0;
      v = Math.trunc(v) || 0;
      if (k === "i") return v >= -2147483648 && v <= 2147483647 ? v : wrap(32, true, v);
      if (k === "l") return v;
      return v >= 0 && (k === "U" || v <= 4294967295) ? v : wrap(k === "u" ? 32 : 64, false, v);
    }
    if (k === "b") return yes(v, from);
    if (k === "s") return s(v);
    if (k === "c") return typeof v === "string" ? v.charAt(0) || "\0" : String.fromCharCode(v & 255);
    return nul(v) ? null : v;
  }
  function zero(k) {
    switch (k) {
      case "i": case "l": case "u": case "U": case "d": return 0;
      case "b": return false;
      case "s": return "";
      case "c": return "\0";
      case "a": case "e": return [];
      case "m": case "M": case "v": return obj();
      case "p": return { first: null, second: null };
      default: return null;
    }
  }
  function yes(v, k) {
    if (nul(v)) return false;
    if (k === "o" || k === "t") return true;
    if (k === "c") return code(v) !== 0;
    if (k === "j") return v !== false && v !== 0 && v !== "" && v === v;
    return !!v;
  }
  function big(a, b) { a = a || "i"; b = b || "i"; var order = "ciulUd"; return order.indexOf(a) > order.indexOf(b) ? a : b; }
  function n(v) { return typeof v === "string" ? code(v) : v; }
  function div(a, b) { a = n(a); b = n(b); return b === 0 ? 0 : Math.trunc(a / b) || 0; }
  function dv(k, a, b) { return k.indexOf("d") >= 0 ? n(a) / n(b) : div(a, b); }
  function mod(a, b, k) {
    a = n(a); b = n(b);
    if (k === "U" && a < 0 && b) return Number(BigInt.asUintN(64, BigInt(a)) % BigInt(b));
    return b === 0 ? 0 : a % b || 0;
  }
  function add(k, a, b) {
    if (a instanceof It) return a.by(b);
    if (b instanceof It) return b.by(a);
    if (k === "s" || (k !== "i" && k !== "d" && (typeof a === "string" || typeof b === "string"))) return s(a) + s(b);
    return n(a) + n(b);
  }
  function sub(k, a, b) {
    if (a instanceof It) return b instanceof It ? a.i - b.i : a.by(-b);
    var v = n(a) - n(b);
    return k === "U" || k === "u" ? to(k, v) : v;
  }
  function inc(v, by) { return v instanceof It ? v.by(by) : typeof v === "string" ? String.fromCharCode(code(v) + by) : v + by; }
  function bit(op, a, b) {
    var x = BigInt(Math.trunc(n(a))), y = BigInt(Math.trunc(n(b)));
    return Number(BigInt.asIntN(64, op === "&" ? x & y : op === "|" ? x | y : op === "^" ? x ^ y : op === "<<" ? x << y : x >> y));
  }
  function away(v) { var a = Math.abs(v), r = Math.trunc(a); if (a - r >= 0.5) r++; return v < 0 ? -r : r; }
  function even(v, d) { /* as printf has it: a tie goes to the even digit */
    var a = Math.abs(v), long = a.toFixed(Math.min(100, d + 60)), r = a.toFixed(d), cut = long.length - Math.min(100, d + 60) + d;
    if (isFinite(v) && a < 1e21 && /^50*$/.test(long.slice(d ? cut : cut)) ) { var t = long.slice(0, d ? cut : cut - 1); if (/[02468]$/.test(t)) r = t; }
    return (v < 0 || Object.is(v, -0) ? "-" : "") + r;
  }

  /* ---- the same, before, after ---- */
  function eq(a, b) {
    if (nul(a) || nul(b)) return nul(a) && nul(b);
    if (a === b) return true;
    if (a === NONE || b === NONE) return !$c.size(a === NONE ? b : a);
    if (a instanceof It || b instanceof It) return a instanceof It && b instanceof It && a.i === b.i;
    if (typeof a !== typeof b) return typeof a === "number" && typeof b === "string" ? b.length === 1 && a === code(b) : typeof b === "number" && typeof a === "string" ? a.length === 1 && b === code(a) : false;
    if (Array.isArray(a)) return Array.isArray(b) && a.length === b.length && a.every(function (x, i) { return eq(x, b[i]); });
    if (!plain(a) || !plain(b)) return false;
    var k = keys(a);
    return k.length === keys(b).length && k.every(function (x) { return has(b, x) && eq(a[x], b[x]); });
  }
  function cmp(a, b) {
    if (nul(a) || nul(b)) return nul(a) ? (nul(b) ? 0 : -1) : 1;
    if (a instanceof It) return a.i - b.i;
    if (typeof a === "string" && typeof b === "string") return a < b ? -1 : a > b ? 1 : 0;
    if (typeof a === "object" && typeof b === "object") {
      var x = Array.isArray(a) ? a : parts(a), y = Array.isArray(b) ? b : parts(b);
      for (var i = 0; i < x.length && i < y.length; i++) { var r = cmp(x[i], y[i]); if (r) return r; }
      return x.length - y.length;
    }
    if (typeof a === "string" && a.length !== 1) return 1;
    if (typeof b === "string" && b.length !== 1) return -1;
    return n(a) - n(b);
  }
  function less(a, b) { return cmp(a, b) < 0; }
  function order(f) { f = f || less; return function (a, b) { return f(a, b) ? -1 : f(b, a) ? 1 : 0; }; }

  /* ---- places ---- */
  function It(l, i, k) { this.l = l; this.i = i; this.k = k; } /* k: the keys, when l is a map */
  It.prototype.by = function (x) { return new It(this.l, this.i + Number(x), this.k); };
  It.prototype.valueOf = function () { return this.i; };
  Object.defineProperty(It.prototype, "v", {
    get: function () {
      var len = this.k ? this.k.length : typeof this.l === "string" ? bytes(this.l).length : this.l.length;
      if (this.i < 0 || this.i >= len) throw new Error("There is nothing at the end of a list");
      return this.k ? entry(this.l, this.k[this.i]) : at(this.l, this.i, "");
    },
    set: function (v) { if (this.k || typeof this.l === "string") throw new Error("This can't change"); this.l[this.i] = v; }
  });
  function entry(o, k, num) { /* what a map holds at k: {first, second} */
    var e = { first: num ? Number(k) : k };
    Object.defineProperty(e, "second", { enumerable: true, get: function () { return o[k]; }, set: function (v) { o[k] = v; } });
    return e;
  }
  function begin(l) { return plain(l) ? new It(l, 0, keys(l)) : new It(l, 0); }
  function end(l) { return plain(l) ? new It(l, keys(l).length, keys(l)) : new It(l, typeof l === "string" ? bytes(l).length : l.length); }
  function deref(v) { if (v instanceof It) return v.v; if (nul(v)) throw new Error("There is no value here"); return v; }
  function it(v) { if (v instanceof It) return v; throw new Error("This can't change in the browser"); }
  function at(o, i, k) {
    if (typeof o === "string") return bytes(o).charAt(i) || "\0";
    if (nul(o)) return zero(k);
    var v = Array.isArray(o) ? o[n(i)] : has(o, i) || !plain(o) ? o[i] : undefined;
    return v === undefined ? zero(k) : v;
  }
  function lv(o, k, kind) { if (o[k] === undefined || (plain(o) && !has(o, k))) o[k] = zero(kind); return o[k]; }
  function last(o) { return { get v() { return o[o.length - 1]; }, set v(x) { o[o.length - 1] = x; } }; }
  function mapKeys(o, k) { var l = keys(o); return k === "j" ? l : k === "M" ? l.map(Number).sort(function (a, b) { return a - b; }) : l.sort(function (a, b) { return a < b ? -1 : a > b ? 1 : 0; }); }
  function each(l, k, pairs) {
    if (nul(l) || l === NONE) return [];
    if (l instanceof It) throw new Error("This is no list");
    if (typeof l === "string") return Array.from(l);
    if (isList(l)) return pairs ? Array.from(l).map(parts) : Array.from(l);
    if (k === "j") return [];
    return mapKeys(l, k).map(function (x) { return pairs ? [x, l[x]] : entry(l, x, k === "M"); });
  }
  function idx(l, k) { return nul(l) || k === "j" && plain(l) ? [] : plain(l) ? mapKeys(l, k) : Array.from(l, function (x, i) { return i; }); }
  function spot(l, i, k) {
    if (typeof l === "string") throw new Error("One character of a text can't change in the browser");
    return { get v() { return plain(l) ? entry(l, i, k === "M") : l[i]; }, set v(x) { l[i] = x; } };
  }
  function parts(v) { return Array.isArray(v) ? v : keys(v).concat(plain(v) && Object.getOwnPropertyDescriptor(v, "second") && keys(v).indexOf("second") < 0 ? ["second"] : []).map(function (k) { return v[k]; }); }

  /* ---- errors ---- */
  var ABOVE = { invalid_argument: "logic_error", out_of_range: "logic_error", domain_error: "logic_error", length_error: "logic_error", range_error: "runtime_error", overflow_error: "runtime_error", underflow_error: "runtime_error", RpcError: "runtime_error" };
  function err(name, message, status) {
    var e = new Error(s(message));
    e.cpp = name;
    if (name === "RpcError") e.status = status === undefined ? 400 : status;
    return e;
  }
  function isRpc(e) { return !!e && (e.cpp === "RpcError" || (!e.cpp && typeof e.status === "number")); }
  function isErr(e, name) { for (var c = e && (e.cpp || (isRpc(e) ? "RpcError" : "")); c; c = ABOVE[c]) if (c === name) return true; return false; }

  /* ---- lyn::Json and what the containers have ---- */
  function numText(v) { return /^[+-]?(\d+\.?\d*|\.\d+)([eE][+-]?\d+)?$/.test(v) && isFinite(Number(v)); }
  function asStr(v, d) { return typeof v === "string" ? v : typeof v === "number" || typeof v === "boolean" ? String(v) : d === undefined ? "" : d; }
  function asDouble(v, d) { return typeof v === "number" ? v : typeof v === "boolean" ? Number(v) : typeof v === "string" && numText(v) ? Number(v) : d === undefined ? 0 : d; }
  function asInt(v, d) { var x = asDouble(v, NaN); return x !== x ? (d === undefined ? 0 : d) : Math.trunc(x) || 0; }
  function asBool(v, d) { return nul(v) ? !!d : typeof v === "string" ? v !== "" && v !== "0" && v !== "false" : yes(v, "j"); }
  function get(o, k) { if (k === undefined) return o; var v = Array.isArray(o) ? o[k] : has(o, k) ? o[k] : null; return v === undefined ? null : v; }
  function arr(v) { return isList(v) ? Array.from(v) : []; }
  function pos(b, w, i) { var r = i; return r < 0 ? NPOS : r; }
  function slice(l, a, b) { if (typeof l === "string") { var y = bytes(l); return text(y.slice(a, b)); } return arr(l).slice(a, b); }
  function find(o, x, from) {
    if (typeof o === "string") { var b = bytes(o), w = bytes(s(x)), f = from || 0; return f > b.length ? NPOS : pos(b, w, b.indexOf(w, f)); }
    if (plain(o)) { var k = keys(o), i = k.indexOf(String(x)); return new It(o, i < 0 ? k.length : i, k); }
    var j = o.findIndex(function (y) { return eq(x, y); });
    return new It(o, j < 0 ? o.length : j);
  }
  var m = {
    empty: function (o) { return $c.size(o) === 0; },
    find: find,
    rfind: function (o, x, from) { var b = bytes(o), i = from === undefined || from === NPOS ? b.lastIndexOf(bytes(s(x))) : b.lastIndexOf(bytes(s(x)), from); return i < 0 ? NPOS : i; },
    substr: function (o, a, len) { var b = bytes(o); a = a || 0; if (a > b.length) throw err("out_of_range", "substr"); return text(len === undefined || len === NPOS ? b.slice(a) : b.slice(a, a + len)); },
    starts_with: function (o, x) { return o.startsWith(x); },
    ends_with: function (o, x) { return o.endsWith(x); },
    contains: function (o, x) { return typeof o === "string" ? o.indexOf(x) >= 0 : plain(o) ? has(o, x) : arr(o).some(function (y) { return eq(x, y); }); },
    front: function (o) { return at(o, 0, ""); },
    back: function (o) { return typeof o === "string" ? bytes(o).slice(-1) : o[o.length - 1]; },
    at: function (o, i) { if (plain(o) ? !has(o, i) : !(i >= 0 && i < $c.size(o))) throw err("out_of_range", "at"); return at(o, i, ""); },
    count: function (o, x) { return m.contains(o, x) ? 1 : 0; },
    c_str: s, data: function (o) { return o; },
    begin: begin, end: end, cbegin: begin, cend: end,
    has_value: function (o) { return !nul(o); },
    value: function (o) { if (nul(o)) throw err("bad_optional_access", "bad optional access"); return o; },
    value_or: function (o, d) { return nul(o) ? d : o; },
    what: function (e) { return s(e && e.message); },
    status: function (e) { return e && typeof e.status === "number" ? e.status : 0; },
    compare: function (a, b) { return a < b ? -1 : a > b ? 1 : 0; },
    has: has, get: get,
    str: function (o, k, d) { return asStr(get(o, k), d); },
    integer: function (o, k, d) { return asInt(get(o, k), d); },
    num: function (o, k, d) { return asDouble(get(o, k), d); },
    flag: function (o, k, d) { return asBool(get(o, k), d); },
    keys: keys,
    values: function (o) { return Array.isArray(o) ? o : keys(o).map(function (k) { return o[k]; }); },
    entries: function (o) { return keys(o).map(function (k) { return entry(o, k); }); },
    asStr: asStr, asInt: asInt, asDouble: asDouble, asBool: asBool,
    isNull: nul, isArray: Array.isArray, isObject: plain,
    isString: function (v) { return typeof v === "string"; },
    isNumber: function (v) { return typeof v === "number"; },
    isBool: function (v) { return typeof v === "boolean"; },
    isInt: function (v) { return Number.isInteger(v); },
    isDouble: function (v) { return typeof v === "number" && !Number.isInteger(v); },
    stringify: function (v) { return php().json(v); },
    arr: arr,
    map: function (l, f) { return each(l, "a").map(function (x, i) { return f(x, i); }); },
    filter: function (l, f) { return each(l, "a").filter(function (x) { return f(x); }); },
    findIndex: function (l, f) { return arr(l).findIndex(function (x) { return f(x); }); },
    some: function (l, f) { return arr(l).some(function (x) { return f(x); }); },
    every: function (l, f) { return arr(l).every(function (x) { return f(x); }); },
    reduce: function (l, f, first) { return arr(l).reduce(function (a, b) { return f(a, b); }, first); },
    sorted: function (l, f) { return arr(l).sort(order(f)); },
    reversed: function (l) { return arr(l).reverse(); },
    slice: slice,
    join: function (l, b) { return arr(l).map(function (x) { return asStr(x); }).join(b === undefined ? ", " : b); },
    indexOf: function (l, x) { return arr(l).findIndex(function (y) { return eq(x, y); }); },
    merged: function (a, b) { var o = plain(a) ? copy(a) : obj(); keys(b).forEach(function (k) { put(o, k, copy(b[k])); }); return o; },
    sum: function (l, f) { return arr(l).reduce(function (a, x) { return a + (f ? Number(f(x)) : asDouble(x)); }, 0); },
    capacity: function (o) { return $c.size(o); }
  };

  /* ---- calls that change a container: [the container after it, the value of the call] ---- */
  function drop(o, k) { php().delKey(o, String(k)); }
  function change(f, o, a) {
    var i, j, b;
    if (o === NONE) o = obj();
    switch (f) {
      case "push_back": case "push": case "emplace_back":
        if (typeof o === "string") return [o + to("c", a[0])];
        if (!Array.isArray(o)) o = [];
        o.push(a[0]);
        return [o, o[o.length - 1]];
      case "push_front": o.unshift(a[0]); return [o];
      case "pop_back": if (typeof o === "string") return [text(bytes(o).slice(0, -1))]; o.pop(); return [o];
      case "pop_front": o.shift(); return [o];
      case "clear": if (typeof o === "string") return [""]; if (Array.isArray(o)) o.length = 0; else if (plain(o)) keys(o).forEach(function (k) { drop(o, k); }); else o = null; return [o];
      case "append": return [o + s(a[0])];
      case "assign":
        if (typeof o === "string") return [a.length > 1 ? String(a[1]).repeat(a[0]) : s(a[0])];
        b = a[0] instanceof It ? a[0].l.slice(a[0].i, a[1].i) : Array.isArray(a[0]) ? a[0] : Array.from({ length: a[0] }, function () { return copy(a[1]); });
        o.splice.apply(o, [0, o.length].concat(b.map(copy)));
        return [o];
      case "resize":
        if (typeof o === "string") { b = bytes(o); return [text(b.length > a[0] ? b.slice(0, a[0]) : b + (a[1] === NONE ? "\0" : a[1]).repeat(a[0] - b.length))]; }
        if (o.length > a[0]) o.length = a[0];
        while (o.length < a[0]) { if (a[1] === NONE && !o.length) throw new Error("resize: say what the new places hold"); o.push(a[1] === NONE ? zero(typeof o[0] === "number" ? "i" : typeof o[0] === "string" ? "s" : typeof o[0] === "boolean" ? "b" : Array.isArray(o[0]) ? "a" : "m") : copy(a[1])); }
        return [o];
      case "insert": case "emplace":
        if (typeof o === "string") { b = bytes(o); return [text(b.slice(0, a[0]) + bytes(s(a[1])) + b.slice(a[0]))]; }
        if (plain(o)) {
          var key = a.length > 1 ? a[0] : parts(a[0])[0], val = a.length > 1 ? a[1] : parts(a[0])[1], fresh = !has(o, key);
          if (fresh) put(o, key, val);
          return [o, { first: find(o, key), second: fresh }];
        }
        if (a[0] instanceof It) {
          if (a.length === 3) { b = a[1].l.slice(a[1].i, a[2].i).map(copy); o.splice.apply(o, [a[0].i, 0].concat(b)); } else o.splice(a[0].i, 0, a[1]);
          return [o, new It(o, a[0].i)];
        }
        for (i = 0; i < o.length && less(o[i], a[0]); i++);
        b = i >= o.length || !eq(o[i], a[0]);
        if (b) o.splice(i, 0, a[0]);
        return [o, { first: new It(o, i), second: b }];
      case "insert_or_assign": b = !has(o, a[0]); put(o, a[0], a[1]); return [o, { first: find(o, a[0]), second: b }];
      case "try_emplace": b = !has(o, a[0]); if (b) put(o, a[0], a[1]); return [o, { first: find(o, a[0]), second: b }];
      case "set": if (!plain(o)) o = obj(); put(o, a[0], a[1]); return [o];
      case "erase":
        if (typeof o === "string") { b = bytes(o); i = a[0] instanceof It ? a[0].i : a[0] || 0; j = a[0] instanceof It ? 1 : a[1] === undefined || a[1] === NPOS ? b.length : a[1]; return [text(b.slice(0, i) + b.slice(i + j))]; }
        if (plain(o)) {
          if (a[0] instanceof It) { b = a[0].k[a[0].i]; drop(o, b); return [o, new It(o, a[0].i, keys(o))]; }
          b = has(o, a[0]); if (b) drop(o, a[0]); return [o, b ? 1 : 0];
        }
        if (nul(o)) return [o, 0];
        if (a[0] instanceof It) { o.splice(a[0].i, a.length > 1 ? a[1].i - a[0].i : 1); return [o, new It(o, a[0].i)]; }
        i = o.findIndex(function (x) { return eq(x, a[0]); });
        if (i >= 0) o.splice(i, 1);
        return [o, i >= 0 ? 1 : 0];
      case "remove": /* a[1]: j for Json, which takes the place; std::list takes the value */
        if (a[1] === "j") { if (Array.isArray(o) && a[0] >= 0 && a[0] < o.length) o.splice(a[0], 1); return [o]; }
        for (i = o.length; i--;) if (eq(o[i], a[0])) o.splice(i, 1);
        return [o];
      case "reset": return [null];
      default: return [o]; /* reserve, shrink_to_fit */
    }
  }
  function mu(f, o) { return change(f, o, [].slice.call(arguments, 2))[0]; }
  function mv(f, o) { return change(f, o, [].slice.call(arguments, 2))[1]; }

  /* ---- functions of std:: and lyn:: ---- */
  function range(a) { /* (list, ...) or (begin, end, ...) */
    if (a[0] instanceof It) return { l: a[0].l, k: a[0].k, a: a[0].i, b: a[1].i, r: [].slice.call(a, 2) };
    var l = a[0], k = plain(l) ? keys(l) : undefined;
    return { l: l, k: k, a: 0, b: k ? k.length : $c.size(l), r: [].slice.call(a, 1) };
  }
  function item(r, i) { return new It(r.l, i, r.k).v; }
  function search(r, f) { for (var i = r.a; i < r.b; i++) if (f(item(r, i))) return i; return r.b; }
  function same(x) { return function (y) { return eq(x, y); }; }
  function compact(r, drops) { var w = r.a; for (var i = r.a; i < r.b; i++) if (!drops(r.l[i], i, w)) r.l[w++] = r.l[i]; return new It(r.l, w); }
  function best(r, better) { var b = r.a; for (var i = r.a + 1; i < r.b; i++) if (better(item(r, i), item(r, b))) b = i; return new It(r.l, b, r.k); }
  function test(re) { return function (c) { return re.test(String.fromCharCode(code(c))) ? 1 : 0; }; }
  function lib(f) { return function (v) { return f(Number(v)); }; }
  function parse(v, whole, what) { var q = (whole ? /^\s*[+-]?\d+/ : /^\s*[+-]?(\d+\.?\d*|\.\d+)([eE][+-]?\d+)?/).exec(v); if (!q) throw err("invalid_argument", what); return Number(q[0]); }
  function whole(what, max) { return function (v) { var x = parse(v, true, what); if (Math.abs(x) > max) throw err("out_of_range", what); return x; }; }
  function reals(what) { return function (v) { return parse(v, false, what); }; }

  function spec(v, k, sp) { /* std::format: [[fill]align][sign][#][0][width][.digits][type] */
    var q = /^(?:(.)?([<>^]))?([+ -])?(#)?(0)?(\d+)?(?:\.(\d+))?([a-zA-Z%])?$/u.exec(sp);
    if (!q) throw new Error("The browser doesn't know {:" + sp + "}");
    var num = "iluUd".indexOf(k) >= 0 && k !== "", ty = q[8] || "", o, neg = "";
    if (k === "b" && !ty) o = v ? "true" : "false";
    else if (k === "c" && !ty) o = s(v);
    else if (num || (k === "b" || k === "c") && ty) {
      var x = n(v);
      x = Number(x);
      neg = x < 0 || Object.is(x, -0) ? "-" : q[3] === "+" || q[3] === " " ? q[3] : "";
      x = Math.abs(x);
      if (k === "d" || "fFeEgG".indexOf(ty) >= 0 && ty) {
        if (ty === "f" || ty === "F" || (!ty && q[7] !== undefined && false)) o = even(x, q[7] === undefined ? 6 : Number(q[7]));
        else if (!ty && q[7] === undefined) { o = String(x); }
        else if (ty === "e") o = x.toExponential(q[7] === undefined ? 6 : Number(q[7])).replace(/e([+-])(\d)$/, "e$10$2");
        else throw new Error("The browser doesn't know {:" + sp + "}");
      } else o = !ty || ty === "d" ? String(x) : ty === "x" ? (q[4] ? "0x" : "") + x.toString(16) : ty === "X" ? (q[4] ? "0X" : "") + x.toString(16).toUpperCase() : ty === "b" ? (q[4] ? "0b" : "") + x.toString(2) : ty === "o" ? x.toString(8) : ty === "c" ? String.fromCharCode(x) : null;
      if (o === null) throw new Error("The browser doesn't know {:" + sp + "}");
    } else { o = s(v); if (q[7] !== undefined) o = Array.from(o).slice(0, Number(q[7])).join(""); }
    var width = Number(q[6] || 0), len = Array.from(neg + o).length, pad = Math.max(0, width - len);
    if (q[5] && !q[2] && num) return neg + "0".repeat(pad) + o;
    var fill = q[1] || " ", al = q[2] || (num ? ">" : "<"), left = al === ">" ? pad : al === "^" ? Math.floor(pad / 2) : 0;
    return fill.repeat(left) + neg + o + fill.repeat(pad - left);
  }
  function format(f) {
    var a = [].slice.call(arguments, 1), k = a.pop(), next = 0;
    return f.replace(/\{\{|\}\}|\{(\d*)(?::([^{}]*))?\}/g, function (all, i, sp) {
      if (all === "{{") return "{";
      if (all === "}}") return "}";
      i = i === "" || i === undefined ? next++ : Number(i);
      return spec(a[i], k[i], sp || "");
    });
  }
  function two(v) { return (v < 10 ? "0" : "") + v; }
  function el(sel) { return typeof sel === "string" ? document.querySelector(sel) : sel; }
  function csrf() { var e = document.querySelector('meta[name="csrf-token"]'); return e ? { "X-CSRF-TOKEN": e.getAttribute("content") } : {}; }

  var f = {
    to_string: function (v, k) { return k === "d" ? even(Number(v), 6) : String(Number(n(v))); },
    stoi: whole("stoi", 2147483648), stol: whole("stol", NPOS / 2), stoll: whole("stoll", NPOS / 2), stod: reals("stod"), stof: reals("stof"),
    min: function (a, b, l) { if (b === undefined) return best(range([a]), less).v; return (l || less)(b, a) ? b : a; },
    max: function (a, b, l) { if (b === undefined) return best(range([a]), function (x, y) { return less(y, x); }).v; return (l || less)(a, b) ? b : a; },
    clamp: function (v, a, b) { return less(v, a) ? a : less(b, v) ? b : v; },
    abs: function (v) { return Math.abs(v); }, fabs: lib(Math.abs), round: away, lround: away, llround: away, floor: lib(Math.floor), ceil: lib(Math.ceil), trunc: lib(Math.trunc), sqrt: lib(Math.sqrt),
    pow: function (a, b) { return Math.pow(a, b); }, fmod: function (a, b) { return a % b; }, log: lib(Math.log), log10: lib(Math.log10), log2: lib(Math.log2), exp: lib(Math.exp), sin: lib(Math.sin), cos: lib(Math.cos), tan: lib(Math.tan),
    atan2: function (a, b) { return Math.atan2(a, b); }, hypot: function (a, b) { return Math.hypot(a, b); },
    make_pair: function (a, b) { return { first: a, second: b }; },
    size: function (l) { return $c.size(l); }, ssize: function (l) { return $c.size(l); }, empty: function (l) { return $c.size(l) === 0; }, begin: begin, end: end,
    find: function () { var r = range(arguments); return new It(r.l, search(r, same(r.r[0])), r.k); },
    find_if: function () { var r = range(arguments); return new It(r.l, search(r, r.r[0]), r.k); },
    find_if_not: function () { var r = range(arguments); return new It(r.l, search(r, function (x) { return !r.r[0](x); }), r.k); },
    count: function () { var r = range(arguments), c = 0, t = same(r.r[0]); for (var i = r.a; i < r.b; i++) if (t(item(r, i))) c++; return c; },
    count_if: function () { var r = range(arguments), c = 0; for (var i = r.a; i < r.b; i++) if (r.r[0](item(r, i))) c++; return c; },
    any_of: function () { var r = range(arguments); return search(r, r.r[0]) < r.b; },
    none_of: function () { var r = range(arguments); return search(r, r.r[0]) >= r.b; },
    all_of: function () { var r = range(arguments); return search(r, function (x) { return !r.r[0](x); }) >= r.b; },
    accumulate: function () { var a = [].slice.call(arguments), k = a.pop(), r = range(a), v = r.r[0], by = r.r[1]; for (var i = r.a; i < r.b; i++) v = to(k, by ? by(v, item(r, i)) : add(k, v, item(r, i)), ""); return v; },
    sort: function () { var r = range(arguments), p = r.l.slice(r.a, r.b).sort(order(r.r[0])); p.forEach(function (x, i) { r.l[r.a + i] = x; }); },
    reverse: function () { var r = range(arguments), p = r.l.slice(r.a, r.b).reverse(); p.forEach(function (x, i) { r.l[r.a + i] = x; }); },
    max_element: function () { var r = range(arguments), l = r.r[0] || less; return best(r, function (x, b) { return l(b, x); }); },
    min_element: function () { var r = range(arguments); return best(r, r.r[0] || less); },
    remove_if: function () { var r = range(arguments); return compact(r, r.r[0]); },
    remove: function () { var r = range(arguments); return compact(r, same(r.r[0])); },
    unique: function () { var r = range(arguments); return compact(r, function (x, i, w) { return w > r.a && eq(r.l[w - 1], x); }); },
    erase_if: function (l, t) { var c = 0; if (plain(l)) keys(l).forEach(function (k) { if (t(entry(l, k))) { drop(l, k); c++; } }); else for (var i = l.length; i--;) if (t(l[i])) { l.splice(i, 1); c++; } return c; },
    erase: function (l, v) { return f.erase_if(l, same(v)); },
    for_each: function () { var r = range(arguments); for (var i = r.a; i < r.b; i++) r.r[0](item(r, i)); },
    distance: function (a, b) { return b.i - a.i; }, next: function (a, b) { return a.by(b === undefined ? 1 : b); }, prev: function (a, b) { return a.by(b === undefined ? -1 : -b); },
    iota: function () { var r = range(arguments), v = r.r[0]; for (var i = r.a; i < r.b; i++) { r.l[i] = v; v = inc(v, 1); } },
    fill: function () { var r = range(arguments); for (var i = r.a; i < r.b; i++) r.l[i] = copy(r.r[0]); },
    toupper: function (c) { c = code(c); return c >= 97 && c <= 122 ? c - 32 : c; }, tolower: function (c) { c = code(c); return c >= 65 && c <= 90 ? c + 32 : c; },
    isdigit: test(/[0-9]/), isalpha: test(/[A-Za-z]/), isalnum: test(/[A-Za-z0-9]/), isspace: test(/[ \t-\r]/), isupper: test(/[A-Z]/), islower: test(/[a-z]/), ispunct: test(/[!-\/:-@[-`{-~]/),
    format: format,
    string: function (a, b) { return b === undefined ? s(a) : to("c", b).repeat(a); },
    contains: function () { var r = range(arguments); return search(r, same(r.r[0])) < r.b; },
    equal: function (a, b, c) { for (var i = a.i; i < b.i; i++) if (!eq(a.l[i], c.l[c.i + i - a.i])) return false; return true; },
    upper: function (v) { return v.replace(/[a-z]+/g, function (x) { return x.toUpperCase(); }); }, lower: function (v) { return v.replace(/[A-Z]+/g, function (x) { return x.toLowerCase(); }); },
    trim: function (v) { return v.replace(/^[ \t-\r]+|[ \t-\r]+$/g, ""); },
    split: function (v, b) { return v.split(b); }, join: m.join, slice: slice, replace: function (v, a, b) { return a === "" ? v : v.split(a).join(b); },
    sumValues: function (o) { return m.values(o).reduce(function (a, x) { return a + asInt(x); }, 0); },
    map: function (l, fn) { return each(l, "a").map(function (x, i) { return fn(x, i); }); }, filter: function (l, fn) { return each(l, "a").filter(function (x) { return fn(x); }); },
    sorted: function (l, fn) { return each(l, "a").sort(order(fn)); }, reversed: function (l) { return each(l, "a").reverse(); }, sum: function (l, fn) { return each(l, "a").reduce(function (a, x) { return a + (fn ? fn(x) : typeof x === "number" ? x : asDouble(x)); }, 0); },
    range: function (a, b) { var o = []; for (var i = b === undefined ? 0 : a, e = b === undefined ? a : b; i < e; i++) o.push(i); return o; },
    toInt: function (v, d) { var q = /^[ \t-\r]*([+-]?\d+)/.exec(v); return q ? Number(q[1]) : d === undefined ? 0 : d; },
    toDouble: function (v, d) { var q = /^[ \t-\r]*([+-]?(\d+\.?\d*|\.\d+)([eE][+-]?\d+)?)/.exec(v); return q && !/[xXnN]/.test(v) && isFinite(Number(q[1])) ? Number(q[1]) : d === undefined ? 0 : d; },
    initials: function (v) { return v.split(" ").filter(Boolean).slice(0, 2).map(function (w) { return f.upper(Array.from(w)[0]); }).join(""); },
    urlEncode: function (v) { return encodeURIComponent(v).replace(/[!'()*]/g, function (c) { return "%" + code(c).toString(16).toUpperCase(); }); },
    Fmt_money: $c.fmtMoney, Fmt_moneyCents: function (c, sign) { return $c.fmtMoney(c / 100, sign); },
    Fmt_fixed: function (v, d) { return Number(v).toFixed(d === undefined ? 2 : Math.max(0, Math.min(20, d))); },
    Fmt_count: function (v) { return String(v).replace(/\B(?=(\d{3})+$)/g, ","); },
    Json_parse: function (t) { try { return php().parseJson(t); } catch (e) { return null; } },
    toJson: function (v) { return v; },
    object: function (l) { var o = obj(); l.forEach(function (p) { var q = parts(p); put(o, q[0], q[1]); }); return o; },
    set: function (l) { var o = []; l.forEach(function (x) { o = mu("insert", o, x); }); return o; },
    Date_now: function () { return Math.floor(Date.now() / 1000); }, Date_nowMs: function () { return Date.now(); },
    Date_today: function () { var d = new Date(); return d.getFullYear() + "-" + two(d.getMonth() + 1) + "-" + two(d.getDate()); },
    /* in handlers only */
    reload: function () { location.reload(); }, confirm: function (v) { return g.confirm(v); }, alert: function (v) { g.alert(v); }, prompt: function (v, d) { return g.prompt(v, d || "") || ""; },
    later: function (ms, fn) { return setTimeout(fn, ms); }, every: function (ms, fn) { return setInterval(fn, ms); }, stop: function (t) { clearTimeout(t); clearInterval(t); },
    store: function (k, v) { try { localStorage.setItem(k, php().json(v)); } catch (e) { /* no room, or not allowed */ } },
    stored: function (k, d) { try { var t = localStorage.getItem(k); return t === null ? (d === undefined ? null : d) : php().parseJson(t); } catch (e) { return d === undefined ? null : d; } },
    copyText: function (v) { return navigator.clipboard && navigator.clipboard.writeText(v); }, focus: function (q) { var e = el(q); if (e) e.focus(); }, print: function () { g.print(); }, debug: function (v) { console.log(v); },
    setStyle: function (q, k, v) { if (v === undefined) document.documentElement.style.setProperty(q, k); else document.querySelectorAll(q).forEach(function (e) { e.style.setProperty(k, v); }); },
    setAttribute: function (q, k, v) { document.querySelectorAll(q).forEach(function (e) { e.setAttribute(k, v); }); }, removeAttribute: function (q, k) { document.querySelectorAll(q).forEach(function (e) { e.removeAttribute(k); }); },
    upload: async function (url, files, fields) {
      var d = new FormData();
      keys(fields).forEach(function (k) { d.append(k, asStr(fields[k])); });
      (isList(files) ? Array.from(files) : [files]).forEach(function (x) { d.append("file", x); });
      var r = await fetch(url, { method: "POST", body: d, credentials: "same-origin", headers: csrf() }), t = await r.text(), v = null;
      try { v = php().parseJson(t); } catch (e) { /* no JSON */ }
      if (!r.ok) throw err("RpcError", plain(v) && typeof v.error === "string" ? v.error : "The upload failed (" + r.status + ")", r.status);
      return v;
    }
  };
  f.stable_sort = f.sort;

  Object.assign($c, {
    npos: NPOS, NONE: NONE, obj: obj, s: s, sa: function (v) { return typeof v === "number" ? to("c", v) : s(v); }, yes: yes, eq: eq, cmp: cmp, code: code, div: div, dv: dv, big: big, mod: mod, add: add, sub: sub, bit: bit, inc: inc, to: to, copy: copy,
    make: function (d, v) { var o = copy(d); keys(v).forEach(function (k) { o[k] = v[k]; }); return o; },
    pair: function (l) { return { first: l[0], second: l[1] }; },
    parts: parts, deref: deref, it: it, at: at, lv: lv, last: last, each: each, idx: idx, spot: spot,
    size: function (o) { return nul(o) ? 0 : typeof o === "string" ? bytes(o).length : isList(o) ? o.length : keys(o).length; },
    swap: function (a, b, setA, setB) { a = copy(a); b = copy(b); setA(b); if (setB) setB(a); return a; },
    err: err, isRpc: isRpc, isErr: isErr, m: m, mu: mu, mv: mv, f: f
  });
})(typeof window !== "undefined" ? window : globalThis);
