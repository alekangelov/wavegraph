// SPDX-License-Identifier: Apache-2.0
// WaveGraph Godot bridge — the proof behind Live Link's pairing code.
//
// The code itself never crosses the network. The game sends a salt and a fresh
// nonce, Studio answers with its own nonce and an HMAC over both, the game
// answers that with another: each side shows it knows the code, and neither
// proof is worth anything on another connection. A code is short, so its key is
// stretched (PBKDF2): who records a pairing can't try them all in a day.
//
// Standard C++ only, no dependencies: the Unity and Unreal plugins have
// the same file (wge_pairing.h).

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <random>
#include <string>

namespace wgpair {

constexpr int ROUNDS = 100000; // about 30 ms, once per listen

using Digest = std::string; // 32 bytes

// FIPS 180-4.
class Sha256 {
public:
	void add(const void *p_data, size_t p_size) {
		const uint8_t *d = static_cast<const uint8_t *>(p_data);
		total += p_size;
		while (p_size > 0) {
			const size_t n = p_size < 64 - used ? p_size : 64 - used;
			std::memcpy(block + used, d, n);
			used += n;
			d += n;
			p_size -= n;
			if (used == 64) {
				compress();
				used = 0;
			}
		}
	}
	void add(const std::string &p_text) { add(p_text.data(), p_text.size()); }
	Digest finish() {
		const uint64_t bits = total * 8;
		const uint8_t one = 0x80, zero = 0;
		add(&one, 1);
		while (used != 56) {
			add(&zero, 1);
		}
		uint8_t length[8];
		for (int i = 0; i < 8; i++) {
			length[i] = uint8_t(bits >> (56 - 8 * i));
		}
		add(length, 8);
		Digest out(32, '\0');
		for (int i = 0; i < 32; i++) {
			out[size_t(i)] = char(uint8_t(h[i / 4] >> (24 - 8 * (i % 4))));
		}
		return out;
	}

private:
	uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
	uint8_t block[64] = {};
	size_t used = 0;
	uint64_t total = 0;

	static uint32_t rot(uint32_t p_v, int p_n) { return (p_v >> p_n) | (p_v << (32 - p_n)); }
	void compress() {
		static const uint32_t k[64] = { 0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
			0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
			0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
			0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
			0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
			0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
			0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
			0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
		uint32_t w[64];
		for (int i = 0; i < 16; i++) {
			w[i] = uint32_t(block[i * 4]) << 24 | uint32_t(block[i * 4 + 1]) << 16 | uint32_t(block[i * 4 + 2]) << 8 | uint32_t(block[i * 4 + 3]);
		}
		for (int i = 16; i < 64; i++) {
			const uint32_t a = w[i - 15], b = w[i - 2];
			w[i] = w[i - 16] + (rot(a, 7) ^ rot(a, 18) ^ (a >> 3)) + w[i - 7] + (rot(b, 17) ^ rot(b, 19) ^ (b >> 10));
		}
		uint32_t s[8];
		std::memcpy(s, h, sizeof(s));
		for (int i = 0; i < 64; i++) {
			const uint32_t t1 = s[7] + (rot(s[4], 6) ^ rot(s[4], 11) ^ rot(s[4], 25)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + k[i] + w[i];
			const uint32_t t2 = (rot(s[0], 2) ^ rot(s[0], 13) ^ rot(s[0], 22)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
			s[7] = s[6];
			s[6] = s[5];
			s[5] = s[4];
			s[4] = s[3] + t1;
			s[3] = s[2];
			s[2] = s[1];
			s[1] = s[0];
			s[0] = t1 + t2;
		}
		for (int i = 0; i < 8; i++) {
			h[i] += s[i];
		}
	}
};

// HMAC-SHA256 (RFC 2104); one key, many messages.
class Hmac {
public:
	explicit Hmac(const std::string &p_key) {
		std::string key = p_key;
		if (key.size() > 64) {
			Sha256 s;
			s.add(key);
			key = s.finish();
		}
		key.resize(64, '\0');
		std::string in = key, out = key;
		for (size_t i = 0; i < 64; i++) {
			in[i] = char(uint8_t(key[i]) ^ 0x36);
			out[i] = char(uint8_t(key[i]) ^ 0x5c);
		}
		inner.add(in);
		outer.add(out);
	}
	Digest of(const std::string &p_message) const {
		Sha256 a = inner, b = outer;
		a.add(p_message);
		b.add(a.finish());
		return b.finish();
	}

private:
	Sha256 inner, outer;
};

// The code's key (PBKDF2-HMAC-SHA256, 32 bytes).
inline Digest key_of(const std::string &p_code, const std::string &p_salt, int p_rounds = ROUNDS) {
	const Hmac mac(p_code);
	Digest u = mac.of(p_salt + std::string("\0\0\0\1", 4));
	Digest out = u;
	for (int i = 1; i < p_rounds; i++) {
		u = mac.of(u);
		for (size_t k = 0; k < 32; k++) {
			out[k] = char(out[k] ^ u[k]);
		}
	}
	return out;
}

inline std::string hex(const std::string &p_bytes) {
	static const char digits[] = "0123456789abcdef";
	std::string out;
	for (const char c : p_bytes) {
		out.push_back(digits[uint8_t(c) >> 4]);
		out.push_back(digits[uint8_t(c) & 15]);
	}
	return out;
}

// 16 random bytes as text: salts and nonces.
inline std::string random_text() {
	std::random_device random;
	std::string bytes;
	for (int i = 0; i < 16; i++) {
		bytes.push_back(char(uint8_t(random())));
	}
	return hex(bytes);
}

inline bool is_random_text(const std::string &p_text) {
	return p_text.size() == 32 && p_text.find_first_not_of("0123456789abcdef") == std::string::npos;
}

// What each side sends; the names keep one from being sent back as the other.
inline std::string proof(const Digest &p_key, bool p_from_game, const std::string &p_game_nonce, const std::string &p_client_nonce) {
	return hex(Hmac(p_key).of(std::string(p_from_game ? "wavegraph-live game " : "wavegraph-live client ") + p_game_nonce + " " + p_client_nonce));
}

// Takes the same time wherever they differ.
inline bool same(const std::string &p_a, const std::string &p_b) {
	unsigned diff = p_a.size() == p_b.size() ? 0u : 1u;
	for (size_t i = 0; i < p_a.size(); i++) {
		diff |= unsigned(uint8_t(p_a[i])) ^ unsigned(uint8_t(i < p_b.size() ? p_b[i] : '\0'));
	}
	return diff == 0;
}

} // namespace wgpair
