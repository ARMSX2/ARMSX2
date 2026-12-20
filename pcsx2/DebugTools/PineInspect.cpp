// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

#include "DebugTools/PineInspect.h"

#include "Catalog/Json.h"
#include "DebugTools/MipsAssembler.h"
#include "IopMem.h"
#include "MemoryTypes.h"
#include "R3000A.h"
#include "R5900OpcodeTables.h"
#include "VMManager.h"
#include "VUmicro.h"
#include "ps2/BiosTools.h"
#include "vtlb.h"

#include "common/StringUtil.h"
#include "fmt/format.h"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstring>
#include <iterator>
#include <map>
#include <optional>
#include <string_view>
#include <type_traits>
#include <vector>

namespace PineDebug
{
	namespace
	{
		using rapidjson::Value;
		using Text = std::string_view;

		Text String(const Value& v)
		{
			return v.IsString() ? Text(v.GetString(), v.GetStringLength()) : Text();
		}

		bool Count(const Value& v, u32 max)
		{
			return v.IsUint() && v.GetUint() && v.GetUint() <= max;
		}

		std::optional<u64> Number(Text text, int base)
		{
			if (text.empty())
				return {};
			u64 value;
			const auto end = text.data() + text.size();
			const auto status = std::from_chars(text.data(), end, value, base);
			if (status.ec != std::errc() || status.ptr != end)
				return {};
			return value;
		}

		std::optional<u32> Address(const Value& v)
		{
			const Text text = String(v);
			if (text.size() != 8 || text.find_first_not_of("0123456789abcdef") != Text::npos)
				return {};
			return static_cast<u32>(*Number(text, 16));
		}

		bool Printable(Text text)
		{
			return std::all_of(text.begin(), text.end(), [](char c) { return (c >= 32 && c <= 126) || c == '\t'; });
		}

		std::string Word(u32 value)
		{
			return fmt::format("{:08x}", value);
		}

		std::string Fail(Text error)
		{
			return R"({"ok":false,"effect":"none","error":")" + std::string(error) + "\"}";
		}

		struct Reply : rapidjson::Document
		{
			Reply() { SetObject(); }

			Value Str(Text text)
			{
				return Value(text.data(), static_cast<rapidjson::SizeType>(text.size()), GetAllocator());
			}

			void Put(Value& obj, const char* key, Text text)
			{
				obj.AddMember(rapidjson::StringRef(key), Str(text), GetAllocator());
			}

			// Guest and symbol names may use a legacy encoding. Never export a host directory.
			void Name(Value& obj, const char* key, Text text)
			{
				const size_t slash = text.find_last_of("/\\");
				if (slash != Text::npos)
					text.remove_prefix(slash + 1);
				std::string result(text.substr(0, 192));
				for (auto& c : result)
					if (c < 32 || c > 126)
						c = '?';
				Put(obj, key, result);
			}

			std::string Finish()
			{
				AddMember("ok", true, GetAllocator());
				auto result = Catalog::JsonToString(*this);
				return result.size() > 64000 ? Fail("quota") : result;
			}
		};

		u32 LocalSize(Text space)
		{
			if (space == "ee.scratch")
				return Ps2MemSize::Scratch;
			if (space == "vu0.data")
				return VU0_MEMSIZE;
			if (space == "vu0.micro")
				return VU0_PROGSIZE;
			if (space == "vu1.data")
				return VU1_MEMSIZE;
			if (space == "vu1.micro")
				return VU1_PROGSIZE;
			return 0;
		}

		std::string ReadLocal(const Value& range)
		{
			const auto space = String(range[0]);
			const u8* source;
			if (space == "ee.scratch")
				source = eeMem ? eeMem->Scratch : nullptr;
			else if (space == "vu0.data" || space == "vu0.micro")
				source = space == "vu0.data" ? VU0.Mem : VU0.Micro;
			else
			{
				if (THREAD_VU1)
					return Fail("unsupported");
				source = space == "vu1.data" ? VU1.Mem : VU1.Micro;
			}
			if (!source)
				return Fail("unavailable");
			Reply out;
			out.Put(out, "bytes", StringUtil::EncodeHex(source + *Address(range[1]), range[2].GetUint()));
			return out.Finish();
		}
	} // namespace

	bool ValidInspect(const Value& r)
	{
		if (!r.IsObject() || !r.HasMember("op") || !r.HasMember("at") ||
			String(r["at"]).empty() || String(r["at"]).size() > 21)
			return false;
		const Text op = String(r["op"]);
		auto fields = [&](std::initializer_list<const char*> keys) {
			return r.MemberCount() == 2 + r.HasMember("i") + keys.size() &&
			       std::all_of(keys.begin(), keys.end(), [&](const char* key) { return r.HasMember(key); });
		};
		if (op == "readLocal")
		{
			if (!fields({"range"}))
				return false;
			const Value& range = r["range"];
			if (!range.IsArray() || range.Size() != 3 || !Count(range[2], 4096))
				return false;
			const auto start = Address(range[1]);
			return start && u64(*start) + range[2].GetUint() <= LocalSize(String(range[0]));
		}
		if (!r.HasMember("cpu") || (r["cpu"] != "ee" && r["cpu"] != "iop"))
			return false;
		if (op == "evaluate")
			return fields({"cpu", "expr"}) && !String(r["expr"]).empty() && String(r["expr"]).size() <= 256 && Printable(String(r["expr"]));
		if (op == "modules")
			return fields({"cpu", "limit"}) && Count(r["limit"], 64);
		if (op == "variables")
			return fields({"cpu", "scope", "query", "limit"}) && Count(r["limit"], 64) && r["query"].IsString() &&
			       r["query"].GetStringLength() <= 128 &&
			       (r["scope"] == "global" || r["scope"] == "local" || r["scope"] == "parameter");
		if (!r.HasMember("addr"))
			return false;
		const auto pc = Address(r["addr"]);
		if (!pc || *pc % 4)
			return false;
		if (op == "function")
			return fields({"cpu", "addr", "count"}) && Count(r["count"], 256) &&
			       u64(*pc) + r["count"].GetUint() * 4 <= (u64(1) << 32);
		if (op != "assemble" || !fields({"cpu", "addr", "lines"}) || !r["lines"].IsArray() ||
			r["lines"].Empty() || r["lines"].Size() > 64 || u64(*pc) + r["lines"].Size() * 4 > (u64(1) << 32))
			return false;
		for (const auto& line : r["lines"].GetArray())
			if (String(line).empty() || String(line).size() > 128 || !Printable(String(line)))
				return false;
		return true;
	}

	// Only return a single contiguous extent of main RAM. Never invoke an MMIO handler.
	std::optional<u32> TranslateRam(BreakPointCpu cpu, u32 address, u32 size)
	{
		if (size == 0 || u64(address) + size > (u64(1) << 32))
			return {};
		if (cpu == BREAKPOINT_IOP)
		{
			if (address >= 0x80000000 && address < 0xc0000000)
				address &= 0x1fffffff;
			if (!iopMem || !psxMemRLUT || u64(address) + size > 0x800000)
				return {};
			const u32 mask = Ps2MemSize::ExposedIopRam - 1;
			const u32 base = address & mask;
			if (base + size > Ps2MemSize::ExposedIopRam)
				return {};
			for (u32 page = address & ~0xffffu; page < address + size; page += 65536)
			{
				if (psxMemRLUT[page >> 16] != reinterpret_cast<uptr>(iopMem->Main + (page & mask)))
					return {};
			}
			return base;
		}

		if (cpu != BREAKPOINT_EE || !eeMem || !vtlb_private::vtlbdata.vmap)
			return {};
		u32 base = 0;
		for (u32 done = 0; done < size;)
		{
			const u32 va = address + done;
			const auto page = vtlb_private::vtlbdata.vmap[va >> vtlb_private::VTLB_PAGE_BITS];
			if (page.isHandler(va))
				return {};
			const uptr offset = page.assumePtr(va) - reinterpret_cast<uptr>(eeMem->Main);
			if (offset >= Ps2MemSize::ExposedRam)
				return {};
			if (!done)
			{
				base = static_cast<u32>(offset);
				if (size > Ps2MemSize::ExposedRam - base)
					return {};
			}
			else if (offset != base + done)
				return {};
			done += std::min(size - done, vtlb_private::VTLB_PAGE_SIZE - (va & vtlb_private::VTLB_PAGE_MASK));
		}
		return base;
	}

	namespace
	{
		const u8* Physical(BreakPointCpu cpu, u32 address, u32 size)
		{
			const u64 end = u64(address) + size;
			if (cpu == BREAKPOINT_IOP)
				return iopMem && end <= Ps2MemSize::ExposedIopRam ? iopMem->Main + address : nullptr;
			return eeMem && end <= Ps2MemSize::ExposedRam ? eeMem->Main + address : nullptr;
		}

		// Copy mapped RAM directly. DebugInterface::Read32 can dispatch reads to hardware registers.
		bool ReadValue(BreakPointCpu cpu, u32 addr, void* output, u32 size)
		{
			if (u64(addr) + size > (u64(1) << 32))
				return false;
			auto* bytes = static_cast<u8*>(output);
			while (size)
			{
				const u32 count = std::min(size, vtlb_private::VTLB_PAGE_SIZE - (addr & vtlb_private::VTLB_PAGE_MASK));
				const auto physical = TranslateRam(cpu, addr, count);
				const auto* source = physical ? Physical(cpu, *physical, count) : nullptr;
				if (!source)
					return false;
				std::memcpy(bytes, source, count);
				size -= count;
				bytes += count;
				addr += count;
			}
			return true;
		}

		std::optional<u32> Register(DebugInterface& debug, Text name)
		{
			if (name.starts_with('$'))
			{
				name.remove_prefix(1);
				if (const auto number = Number(name, 10); number && *number < 32)
					return static_cast<u32>(*number);
			}
			if (name.starts_with('r'))
			{
				if (const auto number = Number(name.substr(1), 10); number && *number < 32)
					return static_cast<u32>(*number);
			}
			for (u32 i = 0; i < 35; i++)
				if (name == debug.getRegisterName(0, i))
					return i;
			return {};
		}

		Text TakeToken(Text& input, Text characters)
		{
			const auto len = std::min(input.size(), input.find_first_not_of(characters));
			const auto result = input.substr(0, len);
			input.remove_prefix(len);
			return result;
		}

		constexpr Text IDENT = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_.$:";

		// Compile once so live hits never resolve names, allocate, or call device handlers.
		enum class Context { Assembler, Stopped, Condition, Point };

		enum class Op : u8
		{
			Integer, Floating, Register, Fpr, Target, Load, Store, Read,
			Negate, Invert, Not, Boolean, And, Or, Branch, Jump,
			Equal, Unequal, Less, LessEqual, Greater, GreaterEqual,
			BitOr, BitXor, BitAnd, Left, Right, Add, Subtract, Multiply, Divide, Remainder
		};

		struct Instruction
		{
			Op op;
			u64 value;
		};

		using Code = std::vector<Instruction>;

		struct Scalar
		{
			u64 bits;
			bool floating;

			static Scalar Integer(u64 value) { return {value, false}; }
			static Scalar Float(double value) { return {std::bit_cast<u64>(value == 0.0 ? 0.0 : value), true}; }
			double AsDouble() const { return floating ? std::bit_cast<double>(bits) : static_cast<double>(bits); }
			bool Valid() const { return !floating || (bits & 0x7ff0000000000000ULL) != 0x7ff0000000000000ULL; }
		};

		// EE exponents of 255 are finite. Widen the significand and exponent before arithmetic.
		Scalar FloatingRegister(u32 raw)
		{
			const u32 exponent = (raw >> 23) & 0xff;
			if (!exponent)
				return Scalar::Float(0.0);
			const u64 sign = u64(raw >> 31) << 63;
			const u64 fraction = u64(raw & 0x7fffff) << 29;
			return {sign | (u64(exponent + 896) << 52) | fraction, true};
		}

		template <typename T>
		std::optional<Scalar> Binary(Op op, T a, T b)
		{
			const auto result = [](T value) {
				if constexpr (std::is_integral_v<T>)
					return Scalar::Integer(value);
				else
					return Scalar::Float(value);
			};
			switch (op)
			{
				case Op::Equal: return Scalar::Integer(a == b);
				case Op::Unequal: return Scalar::Integer(a != b);
				case Op::Less: return Scalar::Integer(a < b);
				case Op::LessEqual: return Scalar::Integer(a <= b);
				case Op::Greater: return Scalar::Integer(a > b);
				case Op::GreaterEqual: return Scalar::Integer(a >= b);
				case Op::Add: return result(a + b);
				case Op::Subtract: return result(a - b);
				case Op::Multiply: return result(a * b);
				case Op::Divide: if (b != 0) return result(a / b); break;
				default: break;
			}
			if constexpr (std::is_integral_v<T>)
			{
				switch (op)
				{
					case Op::BitOr: return result(a | b);
					case Op::BitXor: return result(a ^ b);
					case Op::BitAnd: return result(a & b);
					case Op::Left: if (b < 64) return result(a << b); break;
					case Op::Right: if (b < 64) return result(a >> b); break;
					case Op::Remainder: if (b) return result(a % b); break;
					default: break;
				}
			}
			return {};
		}

		bool DecodeAccess(DebugInterface& cpu, u32 pc, PointAccess& access)
		{
			u32 word;
			if (pc % 4 || !ReadValue(cpu.getCpuType(), pc, &word, 4))
				return false;
			if (cpu.getCpuType() == BREAKPOINT_IOP)
			{
				if (!IOPAccessSize(word))
					return false;
				access.store = (word & (1u << 29)) != 0;
				access.load = !access.store;
			}
			else
			{
				const auto flags = R5900::GetInstruction(word).flags;
				access.load = (flags & IS_LOAD) != 0;
				access.store = (flags & IS_STORE) != 0;
				if (access.load == access.store)
					return false;
			}
			const u32 base = cpu.getRegister(0, (word >> 21) & 31)._u32[0];
			access.address = base + static_cast<s16>(word);
			return true;
		}

		std::optional<Scalar> Run(DebugInterface& cpu, u32 pc, const Code& code, PointAccess access = {})
		{
			std::array<Scalar, 32> stack;
			size_t height = 0;
			unsigned reads = 0;
			for (size_t ip = 0; ip < code.size();)
			{
				const auto [op, value] = code[ip++];
				if (op == Op::Jump)
				{
					ip = value;
					continue;
				}
				if (op <= Op::Store)
				{
					if (height == stack.size())
						return {};
					Scalar& item = stack[height++];
					if (op == Op::Integer || op == Op::Floating)
						item = {value, op == Op::Floating};
					else if (op == Op::Register)
						item = Scalar::Integer(value == 32 ? pc : cpu.getRegister(0, static_cast<int>(value))._u64[0]);
					else if (op == Op::Fpr)
						item = FloatingRegister(cpu.getRegister(EECAT_FPR, static_cast<int>(value))._u32[0]);
					else
					{
						if (!access.load && !access.store && (++reads > 16 || !DecodeAccess(cpu, pc, access)))
							return {};
						if (access.load == access.store || (op == Op::Load && !access.load) || (op == Op::Store && !access.store))
							return {};
						item = Scalar::Integer(access.address);
					}
					continue;
				}
				if (!height)
					return {};
				Scalar& top = stack[height - 1];
				switch (op)
				{
					case Op::Negate:
						top = top.floating ? Scalar::Float(-top.AsDouble()) : Scalar::Integer(-top.bits);
						break;
					case Op::Invert:
						if (top.floating)
							return {};
						top.bits = ~top.bits;
						break;
					case Op::Not:
						top = Scalar::Integer(!top.bits);
						break;
					case Op::Boolean:
						top = Scalar::Integer(top.bits != 0);
						break;
					case Op::Branch:
						height--;
						if (!top.bits)
							ip = value;
						break;
					case Op::And:
					case Op::Or:
						if ((top.bits != 0) == (op == Op::Or))
						{
							top = Scalar::Integer(op == Op::Or);
							ip = value;
						}
						else
							height--;
						break;
					default:
					{
						if (height < 2)
							return {};
						Scalar& left = stack[--height - 1];
						if (op == Op::Read)
						{
							const u64 size = top.bits;
							if (++reads > 16 || top.floating || left.floating || left.bits > UINT32_MAX ||
								(size != 1 && size != 2 && size != 4 && size != 8) || left.bits % size)
								return {};
							u64 result = 0;
							if (!ReadValue(cpu.getCpuType(), static_cast<u32>(left.bits), &result, static_cast<u32>(size)))
								return {};
							left = Scalar::Integer(result);
						}
						else
						{
							const auto result = left.floating || top.floating ? Binary(op, left.AsDouble(), top.AsDouble()) :
								Binary(op, left.bits, top.bits);
							if (!result || !result->Valid())
								return {};
							left = *result;
						}
						break;
					}
				}
			}
			if (height != 1)
				return {};
			return stack[0];
		}

		class Expression
		{
		public:
			Expression(DebugInterface& debug, Context context)
				: m_debug(debug)
				, m_context(context)
			{
			}

			Code Compile(Text source)
			{
				m_text = source;
				if (!Parse(0, 0) || !m_text.empty() || m_tokens > 128 || m_code.size() > 192 || !BindSymbols())
					return {};
				return std::move(m_code);
			}

			std::optional<u64> Evaluate(Text source, bool* floating = nullptr)
			{
				const auto value = Run(m_debug, m_debug.getPC(), Compile(source));
				if (!value)
					return {};
				if (floating)
					*floating = value->floating;
				return value->bits;
			}

		private:
			DebugInterface& m_debug;
			Context m_context;
			Code m_code;
			Text m_text;
			unsigned m_tokens = 0;
			std::vector<std::pair<size_t, Text>> m_symbols;

			// Resolve all names in the same database revision. A live point would outlive
			// this lock, so only stopped queries and one-shot assembly accept symbols.
			bool BindSymbols()
			{
				if (m_symbols.empty())
					return true;

				std::map<Text, std::optional<u32>> bindings;
				for (const auto& [index, name] : m_symbols)
					bindings.try_emplace(name);

				bool valid = true;
				m_debug.GetSymbolGuardian().Read([&](const ccc::SymbolDatabase& db) {
					auto bind = [&](Text name, ccc::Address address) {
						auto it = bindings.find(name);
						if (it == bindings.end())
							return;
						if (!address.valid() || (it->second && *it->second != address.value))
							valid = false;
						else
							it->second = address.value;
					};
					// CCC indexes plain names only. Bound the fallback scan of mangled names.
					for (auto& [name, address] : bindings)
					{
						const std::string key(name);
						auto lookup = [&](const auto& symbols) {
							const auto range = symbols.handles_from_name(key);
							if (range.begin() == range.end())
								return;
							const auto* symbol = symbols.symbol_from_handle(range.begin()->second);
							if (!symbol || std::next(range.begin()) != range.end())
								valid = false;
							else
								bind(name, symbol->address());
						};
						lookup(db.functions);
						lookup(db.global_variables);
						lookup(db.labels);
					}
					if (!valid || std::all_of(bindings.begin(), bindings.end(), [](const auto& entry) { return entry.second.has_value(); }))
						return;
					if (u64(db.functions.size()) + db.global_variables.size() > 262144)
					{
						valid = false;
						return;
					}
					for (const auto& fn : db.functions)
						bind(fn.mangled_name(), fn.address());
					for (const auto& global : db.global_variables)
						bind(global.mangled_name(), global.address());
				});
				if (!valid)
					return false;
				for (const auto& [index, name] : m_symbols)
				{
					const auto address = bindings.at(name);
					if (!address)
						return false;
					m_code[index].value = *address;
				}
				return true;
			}

			bool Emit(Op op, u64 value = 0)
			{
				m_code.push_back({op, value});
				return true;
			}

			bool Take(Text token)
			{
				m_text = StringUtil::StripWhitespace(m_text);
				if (!m_text.starts_with(token))
					return false;
				m_text.remove_prefix(token.size());
				m_tokens++;
				return true;
			}

			bool Operand()
			{
				const Text source = m_text;
				constexpr Text word = IDENT.substr(0, IDENT.size() - 1);
				if (TakeToken(m_text, word).empty())
					return false;
				m_tokens++;
				while (m_text.starts_with("::"))
				{
					m_text.remove_prefix(2);
					if (TakeToken(m_text, word).empty())
						return false;
				}
				Text token = source.substr(0, source.size() - m_text.size());
				if ((token.front() == '.' || (token.front() >= '0' && token.front() <= '9')) && token.find('.') != Text::npos)
				{
					if (m_context == Context::Assembler)
						return false;
					if ((token.ends_with('e') || token.ends_with('E')) && (m_text.starts_with('+') || m_text.starts_with('-')))
					{
						m_text.remove_prefix(1);
						if (TakeToken(m_text, "0123456789").empty())
							return false;
						token = source.substr(0, source.size() - m_text.size());
					}
					Text rest;
					const auto value = StringUtil::FromChars<double>(token, &rest);
					if (!value || !rest.empty())
						return false;
					const Scalar literal = Scalar::Float(*value);
					return literal.Valid() && Emit(Op::Floating, literal.bits);
				}

				const auto lower = StringUtil::toLower(token);
				const Text key = lower;
				if (auto reg = Register(m_debug, key))
					return m_context != Context::Assembler && Emit(Op::Register, *reg);
				if (m_context != Context::Assembler)
				{
					const Text name = key.starts_with('$') ? key.substr(1) : key;
					if (name == "s8")
						return Emit(Op::Register, 30);
					if (name.starts_with('f') && name.size() <= 3)
					{
						if (const auto index = Number(name.substr(1), 10))
							return m_debug.getCpuType() == BREAKPOINT_EE && *index < 32 && Emit(Op::Fpr, *index);
					}
					if (m_context != Context::Condition)
					{
						if (name == "target")
							return Emit(Op::Target);
						if (name == "load")
							return Emit(Op::Load);
						if (name == "store")
							return Emit(Op::Store);
					}
				}

				const int base = key.starts_with("0d") ? 10 : key.starts_with("0b") ? 2 : 16;
				const bool prefix = base != 16 || key.starts_with("0x");
				if (const auto value = Number(prefix ? key.substr(2) : key, base))
					return Emit(Op::Integer, *value);
				if (prefix || key.starts_with('$') || (key.front() >= '0' && key.front() <= '9') ||
					m_context == Context::Condition || m_context == Context::Point)
					return false;
				m_symbols.emplace_back(m_code.size(), token);
				return Emit(Op::Integer);
			}

			bool Atom(unsigned depth)
			{
				if (Take("("))
					return Parse(0, depth + 1) && Take(")");
				if ((m_context == Context::Stopped || m_context == Context::Point) && Take("["))
				{
					if (!Parse(0, depth + 1))
						return false;
					if (Take(","))
					{
						if (!Parse(0, depth + 1))
							return false;
					}
					else
						Emit(Op::Integer, 4);
					return Take("]") && Emit(Op::Read);
				}
				if (Take("+"))
					return Parse(11, depth + 1);
				if (Take("-"))
					return Parse(11, depth + 1) && Emit(Op::Negate);
				if (Take("~"))
					return Parse(11, depth + 1) && Emit(Op::Invert);
				if (Take("!"))
					return Parse(11, depth + 1) && Emit(Op::Not);
				return Operand();
			}

			bool Parse(int minimum, unsigned depth)
			{
				if (depth >= 24 || m_tokens >= 128 || !Atom(depth))
					return false;
				struct Operator
				{
					Text text;
					int precedence;
					Op op;
				};
				static constexpr Operator operators[] = {
					{"||", 1, Op::Or}, {"&&", 2, Op::And}, {"|", 3, Op::BitOr}, {"^", 4, Op::BitXor}, {"&", 5, Op::BitAnd},
					{"==", 6, Op::Equal}, {"!=", 6, Op::Unequal}, {"<<", 8, Op::Left}, {">>", 8, Op::Right},
					{"<=", 7, Op::LessEqual}, {">=", 7, Op::GreaterEqual}, {"<", 7, Op::Less}, {">", 7, Op::Greater},
					{"+", 9, Op::Add}, {"-", 9, Op::Subtract}, {"*", 10, Op::Multiply}, {"/", 10, Op::Divide}, {"%", 10, Op::Remainder}};
				while (true)
				{
					m_text = StringUtil::StripWhitespace(m_text);
					if (!minimum && Take("?"))
					{
						const size_t branch = m_code.size();
						Emit(Op::Branch);
						if (!Parse(0, depth + 1) || !Take(":"))
							return false;
						const size_t jump = m_code.size();
						Emit(Op::Jump);
						m_code[branch].value = m_code.size();
						if (!Parse(0, depth + 1))
							return false;
						m_code[jump].value = m_code.size();
						return true;
					}
					const auto* op = std::find_if(std::begin(operators), std::end(operators),
						[this](const auto& token) { return m_text.starts_with(token.text); });
					if (op == std::end(operators) || op->precedence < minimum)
						return true;
					Take(op->text);
					const bool lazy = op->op == Op::And || op->op == Op::Or;
					const size_t branch = m_code.size();
					if (lazy)
						Emit(op->op);
					if (!Parse(op->precedence + 1, depth + 1))
						return false;
					if (lazy)
					{
						Emit(Op::Boolean);
						m_code[branch].value = m_code.size();
					}
					else
						Emit(op->op);
				}
			}
		};

		std::optional<u32> Immediate(char type, int flags, u32 pc, u64 value)
		{
			if (flags & (MO_IPCA | MO_IPCR))
			{
				if (value > UINT32_MAX || value % 4)
					return {};
				const u32 next = pc + 4;
				const u32 target = static_cast<u32>(value);
				if (flags & MO_IPCA)
				{
					if ((target ^ next) & 0xf0000000)
						return {};
					return (target >> 2) & 0x03ffffff;
				}
				const s32 delta = static_cast<s32>(target - next) / 4;
				if (delta < INT16_MIN || delta > INT16_MAX)
					return {};
				return static_cast<u16>(delta);
			}
			if (type == 'a' || type == 'b')
			{
				if (value >= (type == 'a' ? 32u : 1u << 20))
					return {};
				return static_cast<u32>(value << 6);
			}
			if (type != 'i' || (value > UINT16_MAX && value < static_cast<u64>(INT16_MIN)))
				return {};
			return static_cast<u16>(value);
		}

		// Match the desktop assembler's operand templates against bounded string views. The desktop
		// front end assumes fixed-size writable buffers and permits unrestricted address expressions.
		std::optional<u32> Encode(DebugInterface& debug, const tMipsOpcode& opcode, Text args, u32 pc)
		{
			u32 word = opcode.destencoding;
			const bool iop = debug.getCpuType() == BREAKPOINT_IOP;
			Text pattern(opcode.encoding);
			while (!pattern.empty())
			{
				args = StringUtil::StripWhitespace(args);
				const char type = pattern.front();
				pattern.remove_prefix(1);
				if (type == ',' || type == '(' || type == ')')
				{
					if (!args.starts_with(type))
						return {};
					args.remove_prefix(1);
					continue;
				}
				if (type == 'a' || type == 'i' || type == 'I' || type == 'b')
				{
					const size_t len = pattern.starts_with('(') ? args.rfind('(') : args.size();
					if (len == Text::npos)
						return {};
					const auto value = Expression(debug, Context::Assembler).Evaluate(args.substr(0, len));
					if (!value)
						return {};
					const auto immediate = Immediate(type, opcode.flags, pc, *value);
					if (!immediate)
						return {};
					word |= *immediate;
					args.remove_prefix(len);
					continue;
				}

				auto reg = TakeToken(args, IDENT);
				if (type == 's' || type == 't' || type == 'd')
				{
					const auto index = Register(debug, reg);
					if (!index || *index >= 32)
						return {};
					if (type == 's')
					{
						word |= MIPS_RS(*index);
						if (opcode.flags & MO_RSD)
							word |= MIPS_RD(*index);
						if (opcode.flags & MO_RST)
							word |= MIPS_RT(*index);
					}
					else if (type == 'd')
					{
						word |= MIPS_RD(*index);
						if (opcode.flags & MO_RDT)
							word |= MIPS_RT(*index);
					}
					else
						word |= MIPS_RT(*index);
					continue;
				}

				if (iop)
					return {};
				if (reg.starts_with('$'))
					reg.remove_prefix(1);
				char slot = type;
				Text prefix = "f";
				if (type == 'V')
				{
					prefix = "vf";
					if (pattern.starts_with('i'))
					{
						pattern.remove_prefix(1);
						prefix = "vi";
					}
					if (pattern.empty())
						return {};
					slot = pattern.front();
					pattern.remove_prefix(1);
				}
				if (!reg.starts_with(prefix))
					return {};
				const auto index = Number(reg.substr(prefix.size()), 10);
				if (!index || *index >= (prefix == "vi" ? 16u : 32u))
					return {};
				if (slot == 'T' || slot == 't')
					word |= MIPS_FT(static_cast<u32>(*index));
				else if (slot == 'S' || slot == 's')
				{
					word |= MIPS_FS(static_cast<u32>(*index));
					if (opcode.flags & MO_FRSD)
						word |= MIPS_FD(static_cast<u32>(*index));
				}
				else if (slot == 'D' || slot == 'd')
					word |= MIPS_FD(static_cast<u32>(*index));
				else
					return {};
			}
			if (!StringUtil::StripWhitespace(args).empty())
				return {};
			return word;
		}

		std::optional<u32> AssembleLine(DebugInterface& debug, Text line, u32 pc)
		{
			line = StringUtil::StripWhitespace(line);
			const auto mnemonic = TakeToken(line, IDENT);
			if (!line.empty() && line.front() != ' ' && line.front() != '\t')
				return {};
			const bool iop = debug.getCpuType() == BREAKPOINT_IOP;
			const auto& arch = mipsArchs[iop ? MARCH_PSX : MARCH_PS2];
			// The shared table tags these quadword operations as MIPS I.
			if (iop && (mnemonic == "lq" || mnemonic == "sq"))
				return {};
			for (const tMipsOpcode* opcode = MipsOpcodes; opcode->name; opcode++)
			{
				if (mnemonic != opcode->name || !(opcode->archs & arch.supportSets) ||
					(opcode->archs & arch.excludeMask) || (opcode->flags & (MO_64BIT | MO_FPU) & ~arch.flags))
					continue;
				if (auto result = Encode(debug, *opcode, line, pc))
					return result;
			}
			return {};
		}

		std::string Assemble(DebugInterface& debug, const Value& r)
		{
			Reply out;
			Value words(rapidjson::kArrayType);
			u32 pc = *Address(r["addr"]);
			std::string bytes;
			for (const auto& line : r["lines"].GetArray())
			{
				const auto encoded = AssembleLine(debug, String(line), pc);
				if (!encoded)
					return R"({"ok":false,"effect":"none","error":"invalid","addr":")" + Word(pc) + "\"}";
				words.PushBack(out.Str(Word(*encoded)), out.GetAllocator());
				bytes += StringUtil::EncodeHex(reinterpret_cast<const u8*>(&*encoded), 4);
				pc += 4;
			}
			out.AddMember("words", words, out.GetAllocator());
			out.Put(out, "bytes", bytes);
			return out.Finish();
		}

		u32 LoadWord(const u8* bytes)
		{
			u32 value;
			std::memcpy(&value, bytes, sizeof(value));
			return value;
		}

		std::string Modules(DebugInterface& debug, u32 limit)
		{
			Reply out;
			auto& alloc = out.GetAllocator();
			Value modules(rapidjson::kArrayType);
			bool more = false;
			if (debug.getCpuType() == BREAKPOINT_EE)
			{
				debug.GetSymbolGuardian().Read([&](const ccc::SymbolDatabase& db) {
					for (const auto& module : db.modules)
					{
						if (modules.Size() == limit)
						{
							more = true;
							break;
						}
						Value item(rapidjson::kObjectType);
						out.Name(item, "name", module.name());
						if (module.address().valid())
							out.Put(item, "addr", Word(module.address().value));
						item.AddMember("size", module.size(), alloc);
						modules.PushBack(item, alloc);
					}
				});
				out.Put(out, "source", "symbols");
			}
			else
			{
				// The firmware list and its strings contain guest pointers. Follow only in-range RAM
				// links and never call iopMemReadString on an unterminated or device-backed string.
				const u32 head = CurrentBiosInformation.iopModListAddr;
				const auto* root = Physical(BREAKPOINT_IOP, head, 4);
				if (!head || head % 4 || !root)
					return Fail("unavailable");
				std::array<u32, 64> seen{};
				for (u32 link = LoadWord(root); link;)
				{
					if (link % 4 || std::find(seen.begin(), seen.end(), link) != seen.end())
						return Fail("incomplete");
					if (modules.Size() == limit)
					{
						more = true;
						break;
					}
					seen[modules.Size()] = link;
					const auto* module = Physical(BREAKPOINT_IOP, link, 0x28);
					if (!module)
						return Fail("unmapped");
					Value item(rapidjson::kObjectType);
					const u32 addr = LoadWord(module + 4);
					if (addr)
					{
						const auto* name = Physical(BREAKPOINT_IOP, addr, 1);
						if (!name)
							return Fail("unmapped");
						const auto* end = static_cast<const u8*>(std::memchr(name, 0, std::min(193u, Ps2MemSize::ExposedIopRam - addr)));
						if (!end)
							return Fail("incomplete");
						out.Name(item, "name", {reinterpret_cast<const char*>(name), static_cast<size_t>(end - name)});
					}
					item.AddMember("version", LoadWord(module + 8) & 0xffffu, alloc);
					out.Put(item, "entry", Word(LoadWord(module + 0x10)));
					out.Put(item, "gp", Word(LoadWord(module + 0x14)));
					out.Put(item, "addr", Word(LoadWord(module + 0x18)));
					item.AddMember("textSize", LoadWord(module + 0x1c), alloc);
					item.AddMember("dataSize", LoadWord(module + 0x20), alloc);
					item.AddMember("bssSize", LoadWord(module + 0x24), alloc);
					modules.PushBack(item, alloc);
					link = LoadWord(module);
				}
				out.Put(out, "source", "firmware");
			}
			out.AddMember("modules", modules, alloc);
			out.AddMember("more", more, alloc);
			return out.Finish();
		}

		std::string Function(DebugInterface& debug, u32 address, u32 count)
		{
			const bool ee = debug.getCpuType() == BREAKPOINT_EE;
			const u8* bytes = Physical(debug.getCpuType(), address, count * 4);
			if (!bytes)
				return Fail("unmapped");
			Reply out;
			auto& alloc = out.GetAllocator();
			debug.GetSymbolGuardian().Read([&](const ccc::SymbolDatabase& db) {
				if (const auto* symbol = db.functions.symbol_overlapping_address(address))
				{
					out.Name(out, "name", symbol->name());
					out.Name(out, "mangled", symbol->mangled_name());
					out.Put(out, "entry", Word(symbol->address().value));
					out.AddMember("size", symbol->size(), alloc);
					out.AddMember("noReturn", symbol->is_no_return, alloc);
					if (symbol->stack_frame_size >= 0)
						out.AddMember("stackFrame", symbol->stack_frame_size, alloc);
				}
			});

			// Static transfers in the requested window. A register target depends on the dynamic
			// execution path, so report the source register rather than using its current contents.
			ccc::FunctionHash hash;
			Value edges(rapidjson::kArrayType);
			for (u32 i = 0; i < count; i++)
			{
				const u32 word = LoadWord(bytes + 4 * i);
				hash.update(word);
				const u32 pc = address + i * 4;
				const u32 op = word >> 26;
				const u32 rt = (word >> 16) & 31;
				Value edge(rapidjson::kObjectType);
				if (op == 2 || op == 3)
				{
					out.Put(edge, "kind", op == 3 ? "call" : "jump");
					out.Put(edge, "target", Word(((pc + 4) & 0xf0000000) | ((word & 0x03ffffff) << 2)));
				}
				else if (op == 0 && ((word & 0x3f) == 8 || (word & 0x3f) == 9))
				{
					const u32 source = (word >> 21) & 31;
					const bool link = (word & 1) && (word & 0xf800);
					out.Put(edge, "kind", link ? "call" : source == 31 ? "return" :
																		 "jump");
					edge.AddMember("register", source, alloc);
				}
				else if ((op >= 4 && op <= 7) || (ee && op >= 20 && op <= 23) ||
						 (op == 1 && (rt & 15) <= (ee ? 3u : 1u)) ||
						 (ee && op >= 16 && op <= 18 && ((word >> 21) & 31) == 8 && rt < 4))
				{
					out.Put(edge, "kind", op == 1 && (rt & 16) ? "call" : "branch");
					out.Put(edge, "target", Word(pc + 4 + static_cast<s16>(word) * 4));
					edge.AddMember("likely", op >= 20 || ((op == 1 || op >= 16) && (rt & 2)), alloc);
				}
				else
					continue;
				out.Put(edge, "pc", Word(pc));
				out.Put(edge, "word", Word(word));
				edges.PushBack(edge, alloc);
			}
			out.AddMember("edges", edges, alloc);
			out.Put(out, "opcodeHash", Word(hash.get()));
			out.AddMember("count", count, alloc);
			return out.Finish();
		}

		std::string TypeName(const ccc::SymbolDatabase& db, const ccc::ast::Node* type, unsigned depth = 0)
		{
			if (!type || depth == 12)
				return "unknown";
			switch (type->descriptor)
			{
				case ccc::ast::BUILTIN:
					return ccc::ast::builtin_class_to_string(type->as<ccc::ast::BuiltIn>().bclass);
				case ccc::ast::TYPE_NAME:
				{
					const auto* target = db.data_types.symbol_from_handle(type->as<ccc::ast::TypeName>().data_type_handle);
					return target ? target->name().substr(0, 192) : "unknown";
				}
				case ccc::ast::ARRAY:
				{
					const auto& array = type->as<ccc::ast::Array>();
					return fmt::format("{}[{}]", TypeName(db, array.element_type.get(), depth + 1), array.element_count);
				}
				case ccc::ast::POINTER_OR_REFERENCE:
				{
					const auto& pointer = type->as<ccc::ast::PointerOrReference>();
					return TypeName(db, pointer.value_type.get(), depth + 1) + (pointer.is_pointer ? "*" : "&");
				}
				default:
					return ccc::ast::node_type_to_string(*type);
			}
		}

		std::optional<u32> CallerSP(DebugInterface& debug, const ccc::Function& function)
		{
			const u32 sp = debug.getRegister(0, 29)._u32[0];
			if (debug.getPC() == function.address().value)
				return sp;
			s32 frame = function.stack_frame_size;
			if (frame < 0)
			{
				u32 word;
				if (!ReadValue(debug.getCpuType(), function.address().value, &word, 4) || (word >> 16) != 0x27bd)
					return {};
				frame = -static_cast<s16>(word);
			}
			if (frame < 0 || u64(sp) + frame > UINT32_MAX)
				return {};
			return sp + frame;
		}

		std::string Variables(DebugInterface& debug, const Value& request)
		{
			Reply out;
			auto& alloc = out.GetAllocator();
			Value rows(rapidjson::kArrayType);
			const auto pc = debug.getPC();
			const auto scope = String(request["scope"]);
			const auto query = StringUtil::toLower(String(request["query"]));
			const auto limit = request["limit"].GetUint();
			bool more = false;
			bool available = true;
			u32 inspected = 0;
			debug.GetSymbolGuardian().Read([&](const ccc::SymbolDatabase& db) {
				std::optional<u32> caller;
				auto emit = [&](const ccc::Symbol& symbol, auto& storage, const ccc::AddressRange& live) {
					if (!query.empty() && StringUtil::toLower(Text(symbol.name()).substr(0, 192)).find(query) == std::string::npos)
						return;
					Value row(rapidjson::kObjectType);
					out.Name(row, "name", symbol.name());
					out.Name(row, "type", TypeName(db, symbol.type()));
					const u32 size = symbol.size() ? symbol.size() :
					                                 (symbol.type() && symbol.type()->size_bytes > 0 ? static_cast<u32>(symbol.type()->size_bytes) : 0);
					row.AddMember("size", size, alloc);
					bool active = true;
					if (live.low.valid() && live.high.valid())
					{
						out.Put(row, "begin", Word(live.low.value));
						out.Put(row, "end", Word(live.high.value));
						active = pc >= live.low.value && pc < live.high.value;
						row.AddMember("live", active, alloc);
					}
					std::optional<u32> address;
					if constexpr (std::is_same_v<std::decay_t<decltype(storage)>, ccc::RegisterStorage>)
					{
						const auto index = storage.dbx_register_number;
						out.Put(row, "storage", "register");
						if (index >= 0)
							row.AddMember("register", index, alloc);
						if (active && index >= 0 && index < 32 && size && size <= (debug.getCpuType() == BREAKPOINT_EE ? 16u : 4u))
						{
							const auto reg = debug.getRegister(0, index);
							out.Put(row, "bytes", StringUtil::EncodeHex(reinterpret_cast<const u8*>(&reg), size));
						}
					}
					else if constexpr (std::is_same_v<std::decay_t<decltype(storage)>, ccc::StackStorage>)
					{
						out.Put(row, "storage", "stack");
						out.Put(row, "offset", std::to_string(storage.stack_pointer_offset));
						if (caller)
						{
							const s64 location = s64(*caller) + storage.stack_pointer_offset;
							if (location >= 0 && location <= UINT32_MAX)
								address = static_cast<u32>(location);
						}
					}
					else
					{
						out.Put(row, "storage", "global");
						if (symbol.address().valid())
							address = symbol.address().value;
					}
					if (address)
					{
						out.Put(row, "addr", Word(*address));
						std::array<u8, 64> bytes;
						if (active && size && size <= bytes.size() && ReadValue(debug.getCpuType(), *address, bytes.data(), size))
							out.Put(row, "bytes", StringUtil::EncodeHex(bytes.data(), size));
					}
					row.AddMember("available", row.HasMember("bytes"), alloc);
					rows.PushBack(row, alloc);
				};
				auto full = [&]() { more = rows.Size() == limit || ++inspected > 16384; return more; };
				if (scope == "global")
				{
					for (const auto& global : db.global_variables)
					{
						if (full())
							break;
						emit(global, global.storage, {});
					}
					return;
				}
				const auto* function = db.functions.symbol_overlapping_address(pc);
				if (!function || !function->address().valid())
				{
					available = false;
					return;
				}
				out.Name(out, "function", function->name());
				caller = CallerSP(debug, *function);
				if (caller)
					out.Put(out, "callerSP", Word(*caller));
				if (scope == "local" && function->local_variables())
				{
					for (const auto handle : *function->local_variables())
					{
						if (full())
							break;
						if (const auto* local = db.local_variables.symbol_from_handle(handle))
							std::visit([&](const auto& storage) { emit(*local, storage, local->live_range); }, local->storage);
					}
				}
				else if (scope == "parameter" && function->parameter_variables())
				{
					for (const auto handle : *function->parameter_variables())
					{
						if (full())
							break;
						if (const auto* param = db.parameter_variables.symbol_from_handle(handle))
							std::visit([&](const auto& storage) { emit(*param, storage, {}); }, param->storage);
					}
				}
				else
					available = false;
			});
			if (!available)
				return Fail("unavailable");
			out.AddMember("variables", rows, alloc);
			out.AddMember("more", more, alloc);
			return out.Finish();
		}
	} // namespace

	PointExpression CompilePoint(DebugInterface& cpu, std::string_view expression)
	{
		if (expression.empty() || expression.size() > 256)
			return {};
		auto code = Expression(cpu, Context::Point).Compile(expression);
		// The installing PC need not describe the instruction or address that will hit.
		const bool needs_access = std::any_of(code.begin(), code.end(), [](const Instruction& item) {
			return item.op == Op::Target || item.op == Op::Load || item.op == Op::Store;
		});
		if (code.empty() || (!needs_access && !Run(cpu, cpu.getPC(), code)))
			return {};
		return {[code = std::move(code), type = cpu.getCpuType()](DebugInterface& debug, u32 pc, PointAccess access, bool& floating) -> std::optional<u64> {
			if (debug.getCpuType() != type)
				return {};
			const auto value = Run(debug, pc, code, access);
			if (!value)
				return {};
			floating = value->floating;
			return value->bits;
		}};
	}

	std::optional<u64> EvaluatePoint(DebugInterface& cpu, std::string_view expression)
	{
		if (expression.empty() || expression.size() > 256)
			return {};
		return Expression(cpu, Context::Point).Evaluate(expression);
	}

	std::optional<u64> EvaluateCondition(DebugInterface& cpu, std::string_view expression)
	{
		if (expression.empty() || expression.size() > 256)
			return {};
		return Expression(cpu, Context::Condition).Evaluate(expression);
	}

	std::string InspectExtra(const Value& r)
	{
		if (!ValidInspect(r))
			return Fail("invalid");
		if (VMManager::GetState() != VMState::Paused)
			return Fail("stale");
		const Text op = String(r["op"]);
		if (op == "readLocal")
			return ReadLocal(r["range"]);
		auto& debug = DebugInterface::get(r["cpu"] == "ee" ? BREAKPOINT_EE : BREAKPOINT_IOP);
		if (op == "assemble")
			return Assemble(debug, r);
		if (op == "evaluate")
		{
			bool floating = false;
			const auto value = Expression(debug, Context::Stopped).Evaluate(String(r["expr"]), &floating);
			if (!value)
				return Fail("invalid");
			Reply out;
			out.Put(out, "value", fmt::format("{:016x}", *value));
			if (floating)
				out.Put(out, "kind", "f64");
			return out.Finish();
		}
		if (op == "modules")
			return Modules(debug, r["limit"].GetUint());
		if (op == "variables")
			return Variables(debug, r);
		return Function(debug, *Address(r["addr"]), r["count"].GetUint());
	}
} // namespace PineDebug
