// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — Godot Variants as the runtime's typed JSON
// (format: wavegraph/wg.h). Integers stay integers, floats stay floats,
// Vector2 and packed arrays keep their types, so values cross the C API
// unchanged.

#include "runtime_api.h"

#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_float64_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_int64_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/vector2.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace godot;

namespace wgb {

namespace {

void put_string(std::string &r_out, const String &p_s) {
	const CharString utf8 = p_s.utf8();
	r_out += '"';
	for (const char *c = utf8.get_data(); *c; c++) {
		const unsigned char u = (unsigned char)*c;
		switch (u) {
			case '"': r_out += "\\\""; break;
			case '\\': r_out += "\\\\"; break;
			case '\n': r_out += "\\n"; break;
			case '\r': r_out += "\\r"; break;
			case '\t': r_out += "\\t"; break;
			case '\b': r_out += "\\b"; break;
			case '\f': r_out += "\\f"; break;
			default:
				if (u < 0x20) {
					char buf[8];
					std::snprintf(buf, sizeof(buf), "\\u%04x", u);
					r_out += buf;
				} else {
					r_out += char(u);
				}
		}
	}
	r_out += '"';
}

void put_float(std::string &r_out, double p_value) {
	if (std::isnan(p_value)) {
		r_out += "{\"$f\":\"nan\"}";
		return;
	}
	if (std::isinf(p_value)) {
		r_out += p_value < 0 ? "{\"$f\":\"-inf\"}" : "{\"$f\":\"inf\"}";
		return;
	}
	char buf[64];
	std::snprintf(buf, sizeof(buf), "%.17g", p_value);
	r_out += buf;
	if (!std::strpbrk(buf, ".eE")) {
		r_out += ".0";
	}
}

void put_int(std::string &r_out, int64_t p_value) {
	char buf[32];
	std::snprintf(buf, sizeof(buf), "%lld", (long long)p_value);
	r_out += buf;
}

void put(std::string &r_out, const Variant &p_value);

template <typename A, typename F>
void put_packed(std::string &r_out, const char *p_tag, const A &p_array, F p_each) {
	r_out += "{\"";
	r_out += p_tag;
	r_out += "\":[";
	for (int64_t i = 0; i < p_array.size(); i++) {
		if (i) {
			r_out += ',';
		}
		p_each(p_array[i]);
	}
	r_out += "]}";
}

void put(std::string &r_out, const Variant &p_value) {
	switch (p_value.get_type()) {
		case Variant::NIL:
			r_out += "null";
			break;
		case Variant::BOOL:
			r_out += bool(p_value) ? "true" : "false";
			break;
		case Variant::INT:
			put_int(r_out, int64_t(p_value));
			break;
		case Variant::FLOAT:
			put_float(r_out, double(p_value));
			break;
		case Variant::STRING:
		case Variant::STRING_NAME:
		case Variant::NODE_PATH:
			put_string(r_out, String(p_value));
			break;
		case Variant::VECTOR2: {
			const Vector2 v = p_value;
			r_out += "{\"$v2\":[";
			put_float(r_out, v.x);
			r_out += ',';
			put_float(r_out, v.y);
			r_out += "]}";
			break;
		}
		case Variant::VECTOR2I: {
			const Vector2i v = p_value;
			r_out += "{\"$v2\":[";
			put_float(r_out, v.x);
			r_out += ',';
			put_float(r_out, v.y);
			r_out += "]}";
			break;
		}
		case Variant::DICTIONARY: {
			const Dictionary d = p_value;
			const Array keys = d.keys();
			bool plain = true;
			for (int64_t i = 0; i < keys.size(); i++) {
				const Variant::Type t = keys[i].get_type();
				if ((t != Variant::STRING && t != Variant::STRING_NAME) || String(keys[i]).begins_with("$")) {
					plain = false;
					break;
				}
			}
			r_out += plain ? "{" : "{\"$d\":[";
			for (int64_t i = 0; i < keys.size(); i++) {
				if (i) {
					r_out += ',';
				}
				if (plain) {
					put_string(r_out, String(keys[i]));
					r_out += ':';
				} else {
					put(r_out, keys[i]);
					r_out += ',';
				}
				put(r_out, d[keys[i]]);
			}
			r_out += plain ? "}" : "]}";
			break;
		}
		case Variant::ARRAY: {
			const Array a = p_value;
			r_out += '[';
			for (int64_t i = 0; i < a.size(); i++) {
				if (i) {
					r_out += ',';
				}
				put(r_out, a[i]);
			}
			r_out += ']';
			break;
		}
		case Variant::PACKED_BYTE_ARRAY:
			put_packed(r_out, "$pb", PackedByteArray(p_value), [&](uint8_t v) { put_int(r_out, v); });
			break;
		case Variant::PACKED_INT32_ARRAY:
			put_packed(r_out, "$pi32", PackedInt32Array(p_value), [&](int32_t v) { put_int(r_out, v); });
			break;
		case Variant::PACKED_INT64_ARRAY:
			put_packed(r_out, "$pi64", PackedInt64Array(p_value), [&](int64_t v) { put_int(r_out, v); });
			break;
		case Variant::PACKED_FLOAT32_ARRAY:
			put_packed(r_out, "$pf32", PackedFloat32Array(p_value), [&](float v) { put_float(r_out, v); });
			break;
		case Variant::PACKED_FLOAT64_ARRAY:
			put_packed(r_out, "$pf64", PackedFloat64Array(p_value), [&](double v) { put_float(r_out, v); });
			break;
		case Variant::PACKED_STRING_ARRAY:
			put_packed(r_out, "$ps", PackedStringArray(p_value), [&](const String &v) { put_string(r_out, v); });
			break;
		case Variant::PACKED_VECTOR2_ARRAY: {
			const PackedVector2Array a = p_value;
			r_out += "{\"$pv2\":[";
			for (int64_t i = 0; i < a.size(); i++) {
				if (i) {
					r_out += ',';
				}
				put_float(r_out, a[i].x);
				r_out += ',';
				put_float(r_out, a[i].y);
			}
			r_out += "]}";
			break;
		}
		default:
			// Objects, colors, vectors the engine has no use for: their text.
			put_string(r_out, p_value.stringify());
	}
}

struct Parser {
	const char *p;
	bool ok = true;

	void ws() {
		while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
			p++;
		}
	}

	static void utf8(std::string &r_out, uint32_t c) {
		if (c < 0x80) {
			r_out += char(c);
		} else if (c < 0x800) {
			r_out += char(0xC0 | (c >> 6));
			r_out += char(0x80 | (c & 0x3F));
		} else if (c < 0x10000) {
			r_out += char(0xE0 | (c >> 12));
			r_out += char(0x80 | ((c >> 6) & 0x3F));
			r_out += char(0x80 | (c & 0x3F));
		} else {
			r_out += char(0xF0 | (c >> 18));
			r_out += char(0x80 | ((c >> 12) & 0x3F));
			r_out += char(0x80 | ((c >> 6) & 0x3F));
			r_out += char(0x80 | (c & 0x3F));
		}
	}

	uint32_t hex4() {
		uint32_t v = 0;
		for (int i = 0; i < 4; i++) {
			const char c = *p;
			if (!c) {
				ok = false;
				return 0;
			}
			p++;
			v <<= 4;
			if (c >= '0' && c <= '9') {
				v |= uint32_t(c - '0');
			} else if (c >= 'a' && c <= 'f') {
				v |= uint32_t(c - 'a' + 10);
			} else if (c >= 'A' && c <= 'F') {
				v |= uint32_t(c - 'A' + 10);
			}
		}
		return v;
	}

	String string() {
		std::string out;
		p++; // "
		while (*p && *p != '"') {
			if (*p == '\\') {
				p++;
				const char e = *p++;
				switch (e) {
					case 'n': out += '\n'; break;
					case 'r': out += '\r'; break;
					case 't': out += '\t'; break;
					case 'b': out += '\b'; break;
					case 'f': out += '\f'; break;
					case 'u': {
						uint32_t c = hex4();
						if (c >= 0xD800 && c < 0xDC00 && p[0] == '\\' && p[1] == 'u') {
							p += 2;
							const uint32_t lo = hex4();
							c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
						}
						utf8(out, c);
						break;
					}
					default: out += e;
				}
			} else {
				out += *p++;
			}
		}
		if (*p == '"') {
			p++;
		} else {
			ok = false;
		}
		return String::utf8(out.c_str(), int64_t(out.size()));
	}

	Variant number() {
		const char *b = p;
		bool is_float = false;
		if (*p == '-') {
			p++;
		}
		while ((*p >= '0' && *p <= '9') || *p == '.' || *p == 'e' || *p == 'E' || *p == '+' || *p == '-') {
			is_float = is_float || *p == '.' || *p == 'e' || *p == 'E';
			p++;
		}
		if (p == b) {
			ok = false;
			p++;
			return Variant();
		}
		const std::string text(b, size_t(p - b));
		if (is_float) {
			return std::strtod(text.c_str(), nullptr);
		}
		return int64_t(std::strtoll(text.c_str(), nullptr, 10));
	}

	Variant tagged(const String &p_tag, const Variant &p_inner) {
		if (p_tag == "$f") {
			const String s = p_inner;
			return s == "nan" ? double(NAN) : (s == "-inf" ? -double(INFINITY) : double(INFINITY));
		}
		const Array a = p_inner;
		if (p_tag == "$v2") {
			return Vector2(a.size() > 0 ? real_t(double(a[0])) : 0, a.size() > 1 ? real_t(double(a[1])) : 0);
		}
		if (p_tag == "$d") {
			Dictionary d;
			for (int64_t i = 0; i + 1 < a.size(); i += 2) {
				d[a[i]] = a[i + 1];
			}
			return d;
		}
		if (p_tag == "$pi32") {
			PackedInt32Array o;
			o.resize(a.size());
			for (int64_t i = 0; i < a.size(); i++) {
				o.set(i, int32_t(int64_t(a[i])));
			}
			return o;
		}
		if (p_tag == "$pi64") {
			PackedInt64Array o;
			o.resize(a.size());
			for (int64_t i = 0; i < a.size(); i++) {
				o.set(i, int64_t(a[i]));
			}
			return o;
		}
		if (p_tag == "$pf32") {
			PackedFloat32Array o;
			o.resize(a.size());
			for (int64_t i = 0; i < a.size(); i++) {
				o.set(i, float(double(a[i])));
			}
			return o;
		}
		if (p_tag == "$pf64") {
			PackedFloat64Array o;
			o.resize(a.size());
			for (int64_t i = 0; i < a.size(); i++) {
				o.set(i, double(a[i]));
			}
			return o;
		}
		if (p_tag == "$ps") {
			PackedStringArray o;
			for (int64_t i = 0; i < a.size(); i++) {
				o.push_back(String(a[i]));
			}
			return o;
		}
		if (p_tag == "$pv2") {
			PackedVector2Array o;
			o.resize(a.size() / 2);
			for (int64_t i = 0; i + 1 < a.size(); i += 2) {
				o.set(i / 2, Vector2(real_t(double(a[i])), real_t(double(a[i + 1]))));
			}
			return o;
		}
		if (p_tag == "$pb") {
			PackedByteArray o;
			o.resize(a.size());
			for (int64_t i = 0; i < a.size(); i++) {
				o.set(i, uint8_t(int64_t(a[i])));
			}
			return o;
		}
		ok = false;
		return Variant();
	}

	Variant value() {
		ws();
		switch (*p) {
			case '{': {
				p++;
				Dictionary d;
				String first;
				int count = 0;
				ws();
				if (*p == '}') {
					p++;
					return d;
				}
				while (ok && *p) {
					ws();
					if (*p != '"') {
						ok = false;
						break;
					}
					const String key = string();
					ws();
					if (*p == ':') {
						p++;
					}
					const Variant v = value();
					if (count++ == 0) {
						first = key;
					}
					d[key] = v;
					ws();
					if (*p == ',') {
						p++;
						continue;
					}
					if (*p == '}') {
						p++;
					} else {
						ok = false;
					}
					break;
				}
				if (count == 1 && first.begins_with("$")) {
					return tagged(first, d[first]);
				}
				return d;
			}
			case '[': {
				p++;
				Array a;
				ws();
				if (*p == ']') {
					p++;
					return a;
				}
				while (ok && *p) {
					a.push_back(value());
					ws();
					if (*p == ',') {
						p++;
						continue;
					}
					if (*p == ']') {
						p++;
					} else {
						ok = false;
					}
					break;
				}
				return a;
			}
			case '"':
				return string();
			case 't':
				p += 4;
				return true;
			case 'f':
				p += 5;
				return false;
			case 'n':
				p += 4;
				return Variant();
			default:
				return number();
		}
	}
};

} // namespace

std::string encode(const Variant &p_value) {
	std::string out;
	put(out, p_value);
	return out;
}

Variant decode(const char *p_text) {
	if (!p_text || !*p_text) {
		return Variant();
	}
	Parser parser{ p_text };
	const Variant v = parser.value();
	return parser.ok ? v : Variant();
}

} // namespace wgb
