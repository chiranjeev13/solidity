/*
	This file is part of solidity.

	solidity is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	solidity is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with solidity.  If not, see <http://www.gnu.org/licenses/>.
*/
// SPDX-License-Identifier: GPL-3.0
/**
 * Tests covering the EIP-7906 (Transaction Assertions via State Diff Opcode) opcode wiring:
 * TXTRACE, EVENTDATACOPY.
 */

#include <libevmasm/AssemblyItem.h>
#include <libevmasm/GasMeter.h>
#include <libevmasm/Instruction.h>
#include <libevmasm/KnownState.h>
#include <libevmasm/SemanticInformation.h>
#include <liblangutil/EVMVersion.h>

#include <boost/test/unit_test.hpp>

#include <memory>
#include <vector>

using namespace solidity::langutil;
using namespace solidity::evmasm;

namespace solidity::frontend::test
{

namespace
{
	/// Meters @a _instruction on a fresh gas meter after pushing @a _operands, bottom-most operand
	/// first, and returns the total cost including the pushes. The items are kept alive for the
	/// whole metering because KnownState stores pointers to the items it is fed.
	GasMeter::GasConsumption instructionGas(
		std::vector<u256> const& _operands,
		Instruction _instruction,
		EVMVersion _version
	)
	{
		AssemblyItems items;
		for (u256 const& operand: _operands)
			items.emplace_back(operand);
		items.emplace_back(_instruction);

		GasMeter meter(std::make_shared<KnownState>(), _version);
		GasMeter::GasConsumption gas;
		for (AssemblyItem const& item: items)
			gas += meter.estimateMax(item);
		return gas;
	}
}

BOOST_AUTO_TEST_SUITE(EIP7906)

BOOST_AUTO_TEST_CASE(opcode_byte_values_match_spec)
{
	BOOST_CHECK_EQUAL(static_cast<uint8_t>(Instruction::TXTRACE), 0xb6);
	BOOST_CHECK_EQUAL(static_cast<uint8_t>(Instruction::EVENTDATACOPY), 0xb7);
}

BOOST_AUTO_TEST_CASE(instruction_info_round_trip)
{
	EVMVersion const version = EVMVersion::osaka().withEIP7906();

	// TXTRACE pops the selector and its argument and pushes one value.
	InstructionInfo const txtrace = instructionInfo(Instruction::TXTRACE, version);
	BOOST_CHECK_EQUAL(txtrace.name, "TXTRACE");
	BOOST_CHECK_EQUAL(txtrace.args, 2);
	BOOST_CHECK_EQUAL(txtrace.ret, 1);
	BOOST_CHECK(txtrace.gasPriceTier == Tier::WarmAccess);

	// EVENTDATACOPY pops the event index, memOffset, dataOffset and length and pushes nothing.
	InstructionInfo const eventdatacopy = instructionInfo(Instruction::EVENTDATACOPY, version);
	BOOST_CHECK_EQUAL(eventdatacopy.name, "EVENTDATACOPY");
	BOOST_CHECK_EQUAL(eventdatacopy.args, 4);
	BOOST_CHECK_EQUAL(eventdatacopy.ret, 0);
	BOOST_CHECK(eventdatacopy.gasPriceTier == Tier::VeryLow);
}

BOOST_AUTO_TEST_CASE(name_to_instruction_lookup)
{
	auto txtrace = c_instructions.find("TXTRACE");
	BOOST_REQUIRE(txtrace != c_instructions.end());
	BOOST_CHECK(txtrace->second == Instruction::TXTRACE);

	auto eventdatacopy = c_instructions.find("EVENTDATACOPY");
	BOOST_REQUIRE(eventdatacopy != c_instructions.end());
	BOOST_CHECK(eventdatacopy->second == Instruction::EVENTDATACOPY);
}

BOOST_AUTO_TEST_CASE(gated_behind_own_flag)
{
	for (auto instruction: {Instruction::TXTRACE, Instruction::EVENTDATACOPY})
		for (auto const& version: EVMVersion::allVersions())
		{
			BOOST_CHECK_MESSAGE(
				!version.hasOpcode(instruction),
				"EIP-7906 opcode unexpectedly enabled on " + version.name()
			);
			// EIP-8141 alone must not expose the EIP-7906 opcodes.
			BOOST_CHECK_MESSAGE(
				!version.withEIP8141().hasOpcode(instruction),
				"EIP-7906 opcode unexpectedly enabled on " + version.withEIP8141().name()
			);
			BOOST_CHECK_MESSAGE(
				version.withEIP7906().hasOpcode(instruction),
				"EIP-7906 opcode not enabled on " + version.withEIP7906().name()
			);
		}
}

BOOST_AUTO_TEST_CASE(flag_implies_eip8141)
{
	// The opcodes are only valid inside an ASSERT frame of an EIP-8141 frame transaction, so
	// the EIP-8141 opcodes must come along.
	EVMVersion const version = EVMVersion::osaka().withEIP7906();
	BOOST_CHECK(version.hasEIP7906Opcodes());
	BOOST_CHECK(version.hasEIP8141Opcodes());
	BOOST_CHECK(version.hasOpcode(Instruction::FRAMEPARAM));
	BOOST_CHECK(version.hasOpcode(Instruction::APPROVE));
	BOOST_CHECK(!EVMVersion::osaka().withEIP8141().hasEIP7906Opcodes());
	// The flag stays orthogonal to the hardfork ordering.
	BOOST_CHECK(!EVMVersion::homestead().withEIP7906().hasMcopy());
	BOOST_CHECK(EVMVersion::cancun().withEIP7906().hasMcopy());
}

BOOST_AUTO_TEST_CASE(version_string_round_trip)
{
	BOOST_CHECK_EQUAL(EVMVersion::osaka().withEIP7906().name(), "osaka+eip8141+eip7906");
	BOOST_CHECK_EQUAL(EVMVersion::osaka().withEIP8141().name(), "osaka+eip8141");

	auto parsed = EVMVersion::fromString("osaka+eip8141+eip7906");
	BOOST_REQUIRE(parsed.has_value());
	BOOST_CHECK(*parsed == EVMVersion::osaka().withEIP7906());

	// "+eip7906" implies "+eip8141", so the short form parses to the same version.
	auto parsedShort = EVMVersion::fromString("osaka+eip7906");
	BOOST_REQUIRE(parsedShort.has_value());
	BOOST_CHECK(*parsedShort == EVMVersion::osaka().withEIP7906());

	auto parsed8141 = EVMVersion::fromString("osaka+eip8141");
	BOOST_REQUIRE(parsed8141.has_value());
	BOOST_CHECK(!parsed8141->hasEIP7906Opcodes());

	BOOST_CHECK(!EVMVersion::fromString("eip7906").has_value());
	BOOST_CHECK(!EVMVersion::fromString("+eip7906").has_value());
	BOOST_CHECK(!EVMVersion::fromString("osaka+eip7906+eip8141").has_value());

	for (auto const& v: EVMVersion::allVersions())
		BOOST_CHECK(!v.hasEIP7906Opcodes());
}

BOOST_AUTO_TEST_CASE(txtrace_costs_warm_storage_read)
{
	// The spec charges WARM_STORAGE_READ_COST (EIP-2929) for every TXTRACE selector.
	BOOST_CHECK_EQUAL(GasMeter::runGas(Instruction::TXTRACE, EVMVersion::osaka().withEIP7906()), 100);
}

BOOST_AUTO_TEST_CASE(eventdatacopy_priced_like_calldatacopy)
{
	// The spec prices EVENTDATACOPY exactly as CALLDATACOPY: the fixed cost of 3, the per-word
	// copy cost and the standard memory expansion cost.
	EVMVersion const version = EVMVersion::osaka().withEIP7906();
	BOOST_CHECK_EQUAL(GasMeter::runGas(Instruction::EVENTDATACOPY, version), 3);

	// Unlike the EIP-8141 copy instructions, the index is the top-most operand, so the operands
	// are, bottom-up: length, dataOffset, memOffset, eventIndex. The values are all distinct, so
	// that metering the wrong stack slot as the memory offset or the length changes the result.
	u256 const length = 64;
	u256 const dataOffset = 7;
	u256 const memOffset = 128;
	u256 const eventIndex = 5;
	GasMeter::GasConsumption const reference = instructionGas(
		{length, dataOffset, memOffset},
		Instruction::CALLDATACOPY,
		version
	);
	GasMeter::GasConsumption const gas = instructionGas(
		{length, dataOffset, memOffset, eventIndex},
		Instruction::EVENTDATACOPY,
		version
	);
	BOOST_REQUIRE(!reference.isInfinite);
	BOOST_CHECK(!gas.isInfinite);
	// The only difference is the additional push of the event index.
	BOOST_CHECK_EQUAL(gas.value, reference.value + GasMeter::runGas(Instruction::PUSH1, version));
}

BOOST_AUTO_TEST_CASE(eventdatacopy_memory_operation_uses_shifted_operands)
{
	// The memory write starts at operand 1 (memOffset) and spans operand 3 (length).
	auto const operations = SemanticInformation::readWriteOperations(Instruction::EVENTDATACOPY);
	BOOST_REQUIRE_EQUAL(operations.size(), 1);
	BOOST_CHECK(operations.front().location == SemanticInformation::Location::Memory);
	BOOST_CHECK(operations.front().effect == SemanticInformation::Write);
	BOOST_REQUIRE(operations.front().startParameter.has_value());
	BOOST_REQUIRE(operations.front().lengthParameter.has_value());
	BOOST_CHECK_EQUAL(*operations.front().startParameter, 1);
	BOOST_CHECK_EQUAL(*operations.front().lengthParameter, 3);
}

BOOST_AUTO_TEST_CASE(txtrace_reads_state_and_is_not_removable)
{
	// TXTRACE reports the state diff and the logs as of the time of the call, so it depends on
	// preceding operations, like BALANCE.
	BOOST_CHECK(!SemanticInformation::isDeterministic(AssemblyItem(Instruction::TXTRACE)));
	BOOST_CHECK(!SemanticInformation::movable(Instruction::TXTRACE));
	BOOST_CHECK(SemanticInformation::otherState(Instruction::TXTRACE) == SemanticInformation::Read);
	BOOST_CHECK(SemanticInformation::memory(Instruction::TXTRACE) == SemanticInformation::None);
	BOOST_CHECK(SemanticInformation::storage(Instruction::TXTRACE) == SemanticInformation::None);
	// It halts outside of an ASSERT frame and on any invalid selector or index, so an unused
	// result must not lead to its removal.
	BOOST_CHECK(!SemanticInformation::canBeRemoved(Instruction::TXTRACE));
}

BOOST_AUTO_TEST_CASE(eventdatacopy_writes_memory)
{
	BOOST_CHECK(SemanticInformation::memory(Instruction::EVENTDATACOPY) == SemanticInformation::Write);
	BOOST_CHECK(SemanticInformation::storage(Instruction::EVENTDATACOPY) == SemanticInformation::None);
	BOOST_CHECK(!SemanticInformation::movable(Instruction::EVENTDATACOPY));
	BOOST_CHECK(!SemanticInformation::canBeRemoved(Instruction::EVENTDATACOPY));
}

BOOST_AUTO_TEST_CASE(control_flow_and_mutability)
{
	for (auto instruction: {Instruction::TXTRACE, Instruction::EVENTDATACOPY})
	{
		BOOST_CHECK(!SemanticInformation::terminatesControlFlow(instruction));
		BOOST_CHECK(!SemanticInformation::altersControlFlow(AssemblyItem(instruction)));
		BOOST_CHECK(SemanticInformation::invalidInPureFunctions(instruction));
		// Both only read, and ASSERT frames execute as STATICCALL.
		BOOST_CHECK(!SemanticInformation::invalidInViewFunctions(instruction));
	}
}

BOOST_AUTO_TEST_SUITE_END()

} // end namespaces
