// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// USB transfers whose buffer lies in two pages of IOP memory. The transfer descriptor names both pages, and they need
// not be neighbours.

#include "IopMem.h"
#include "USB/qemu-usb/USBinternal.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

namespace
{
	constexpr u32 kHcca = 0x1000;
	constexpr u32 kEndpoint = 0x2000;
	constexpr u32 kTransfer = 0x2100;
	constexpr u32 kLastTransfer = 0x2200; // where the endpoint's list ends
	constexpr u8 kAddress = 1;

	constexpr u32 kPage = 0x1000;
	constexpr u32 kLength = 0x200;
	constexpr u32 kInFirstPage = 0x80;
	constexpr u8 kUntouched = 0xee;

	struct Buffer
	{
		u32 first_page;
		u32 second_page;

		u32 Begin() const { return first_page + kPage - kInFirstPage; }
		u32 Last() const { return second_page + kLength - kInFirstPage - 1; }
	};

	std::vector<u8> s_from_device;
	std::vector<u8> s_to_device;

	// A controller with one device on it, which sends s_from_device and keeps what it is sent in s_to_device.
	class UsbTransfer : public ::testing::TestWithParam<bool>
	{
	protected:
		void SetUp() override
		{
			m_saved_iop = iopMem;
			iopMem = m_iop_block.get();

			s_from_device.resize(kLength);
			for (u32 i = 0; i < kLength; i++)
				s_from_device[i] = static_cast<u8>(i * 7 + (i >> 8) + 1);
			s_to_device.clear();

			m_device->klass.handle_data = [](USBDevice*, USBPacket* packet) {
				if (packet->pid == USB_TOKEN_IN)
				{
					usb_packet_copy(packet, s_from_device.data(), s_from_device.size());
				}
				else
				{
					s_to_device.resize(packet->buffer_size);
					usb_packet_copy(packet, s_to_device.data(), s_to_device.size());
				}
			};
			m_device->speedmask = USB_SPEED_MASK_FULL;
			m_device->attached = true;
			usb_ep_init(m_device.get());

			m_ohci = ohci_create(0x1f801600, 2);
			OHCIPort& port = m_ohci->rhport[0];
			port.port.dev = m_device.get();
			usb_attach(&port.port);
			usb_device_reset(m_device.get());
			m_device->addr = kAddress;
			port.ctrl |= OHCI_PORT_PES;

			m_ohci->hcca = kHcca;
			m_ohci->ctl = OHCI_USB_OPERATIONAL | OHCI_CTL_PLE;
			for (u32 i = 0; i < 32; i++)
				Store(kHcca + i * sizeof(u32), kEndpoint);
		}

		void TearDown() override
		{
			std::free(m_ohci);
			iopMem = m_saved_iop;
		}

		template <typename T>
		static void Store(u32 address, const T& value)
		{
			std::memcpy(&iopMem->Main[address], &value, sizeof(value));
		}

		// Puts one transfer in the endpoint's list and runs a frame.
		void Run(u32 direction, const Buffer& buffer)
		{
			const bool isochronous = GetParam();
			constexpr u32 not_done = (0xfu << OHCI_TD_CC_SHIFT) | (7u << OHCI_TD_DI_SHIFT);
			if (isochronous)
			{
				ohci_iso_td transfer = {};
				transfer.flags = not_done | m_ohci->frame_number;
				transfer.bp = buffer.first_page;
				transfer.next = kLastTransfer;
				transfer.be = buffer.Last();
				transfer.offset[0] = static_cast<u16>(0xe000 | (buffer.Begin() & OHCI_OFFSET_MASK));
				Store(kTransfer, transfer);
			}
			else
			{
				Store(kTransfer, ohci_td{not_done, buffer.Begin(), kLastTransfer, buffer.Last()});
			}
			Store(kEndpoint, ohci_ed{kAddress | (1u << OHCI_ED_EN_SHIFT) | (direction << OHCI_ED_D_SHIFT) |
										 (isochronous ? OHCI_ED_F : 0u) | (0x400u << OHCI_ED_MPS_SHIFT),
								 kLastTransfer, kTransfer, 0});
			ohci_frame_boundary(m_ohci);
		}

		bool Failed() const { return (m_ohci->intr_status & OHCI_INTR_UE) != 0; }

		// The first address in [begin, end) that does not hold `expected`, or `end`.
		static u32 FirstOther(u32 begin, u32 end, u8 expected)
		{
			const u8* const main = iopMem->Main;
			return static_cast<u32>(std::find_if(main + begin, main + end, [=](u8 v) { return v != expected; }) - main);
		}

		OHCIState* m_ohci = nullptr;

	private:
		const std::unique_ptr<IopVM_MemoryAllocMess> m_iop_block = std::make_unique<IopVM_MemoryAllocMess>();
		const std::unique_ptr<USBDevice> m_device = std::make_unique<USBDevice>();
		decltype(iopMem) m_saved_iop;
	};
} // namespace

// The memory behind the first page belongs to something else. Behind the last page there is no memory at all.
TEST_P(UsbTransfer, FromTheDeviceFillsBothPagesAndNothingElse)
{
	const u32 last_page = Ps2MemSize::ExposedIopRam - kPage;
	for (const Buffer& buffer : {Buffer{0x10000, 0x30000}, Buffer{0x30000, 0x10000}, Buffer{last_page, 0x50000}})
	{
		// The controller refuses an isochronous transfer whose second page is the lower one.
		if (GetParam() && buffer.second_page < buffer.first_page)
			continue;

		SCOPED_TRACE(testing::Message() << "pages " << std::hex << buffer.first_page << " and " << buffer.second_page);
		for (const u32 page : {buffer.first_page, buffer.second_page})
			std::memset(&iopMem->Main[page], kUntouched, kPage * 2);

		Run(OHCI_TD_DIR_IN, buffer);
		EXPECT_FALSE(Failed());

		const u8* const sent = s_from_device.data();
		EXPECT_EQ(std::memcmp(&iopMem->Main[buffer.Begin()], sent, kInFirstPage), 0);
		EXPECT_EQ(std::memcmp(&iopMem->Main[buffer.second_page], sent + kInFirstPage, kLength - kInFirstPage), 0);

		const u32 behind_first = buffer.first_page + kPage;
		EXPECT_EQ(FirstOther(buffer.first_page, buffer.Begin(), kUntouched), buffer.Begin());
		EXPECT_EQ(FirstOther(behind_first, behind_first + kPage, kUntouched), behind_first + kPage);
		EXPECT_EQ(FirstOther(buffer.Last() + 1, buffer.second_page + kPage * 2, kUntouched), buffer.second_page + kPage * 2);
	}
}

TEST_P(UsbTransfer, ToTheDeviceComesFromBothPages)
{
	const Buffer buffer{0x10000, 0x30000};
	std::memset(&iopMem->Main[buffer.first_page], kUntouched, kPage * 2);
	std::memcpy(&iopMem->Main[buffer.Begin()], s_from_device.data(), kInFirstPage);
	std::memcpy(&iopMem->Main[buffer.second_page], s_from_device.data() + kInFirstPage, kLength - kInFirstPage);

	Run(OHCI_TD_DIR_OUT, buffer);
	EXPECT_FALSE(Failed());
	EXPECT_EQ(s_to_device, s_from_device);
}

TEST_P(UsbTransfer, ASecondPageOutsideMemoryStopsTheController)
{
	const u32 end = Ps2MemSize::ExposedIopRam;
	std::memset(&iopMem->Main[end], kUntouched, kPage);
	Run(OHCI_TD_DIR_IN, {0x10000, end});
	EXPECT_TRUE(Failed());
	EXPECT_EQ(FirstOther(end, end + kPage, kUntouched), end + kPage);
}

INSTANTIATE_TEST_SUITE_P(, UsbTransfer, ::testing::Bool(),
	[](const testing::TestParamInfo<bool>& info) { return info.param ? "Isochronous" : "General"; });
