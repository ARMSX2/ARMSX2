// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

// Compile the private persistent buffer in isolation to exercise both mapping modes.
#include "GS/Renderers/OpenGL/GLStreamBuffer.cpp"

#include <gtest/gtest.h>

namespace
{
	struct Calls
	{
		u8 bytes[256];
		GLbitfield storage;
		GLbitfield access;
		int waits;
		u8 fences[SyncingStreamBuffer::NUM_SYNC_POINTS];
		int created;
		int deleted;
		int flushes;
		GLintptr offset;
		GLsizeiptr length;
	};

	Calls calls;

	void CheckMapping(bool coherent)
	{
		calls = {};
		GLAD_GL_VERSION_4_4 = 1;
		glGetError = []() -> GLenum { return GL_NO_ERROR; };
		glGenBuffers = [](GLsizei, GLuint* id) { *id = 1; };
		glDeleteBuffers = [](GLsizei, const GLuint*) {};
		glBindBuffer = [](GLenum, GLuint) {};
		glBufferStorage = [](GLenum, GLsizeiptr, const void*, GLbitfield flags) { calls.storage = flags; };
		glMapBufferRange = [](GLenum, GLintptr, GLsizeiptr, GLbitfield flags) -> void* {
			calls.access = flags;
			return calls.bytes;
		};
		glUnmapBuffer = [](GLenum) -> GLboolean { return GL_TRUE; };
		glFenceSync = [](GLenum, GLbitfield) {
			return reinterpret_cast<GLsync>(calls.fences + calls.created++);
		};
		glClientWaitSync = [](GLsync, GLbitfield, GLuint64) -> GLenum {
			++calls.waits;
			return GL_ALREADY_SIGNALED;
		};
		glDeleteSync = [](GLsync sync) {
			ASSERT_NE(sync, nullptr);
			auto* slot = reinterpret_cast<u8*>(sync);
			EXPECT_EQ(*slot, 0);
			*slot = 1;
			++calls.deleted;
		};
		glFlushMappedBufferRange = [](GLenum, GLintptr offset, GLsizeiptr length) {
			++calls.flushes;
			calls.offset = offset;
			calls.length = length;
		};

		auto buffer = BufferStorageStreamBuffer::Create(GL_ARRAY_BUFFER, sizeof(calls.bytes), coherent);
		ASSERT_TRUE(buffer);
		const GLbitfield flags = GL_MAP_WRITE_BIT | GL_MAP_PERSISTENT_BIT | (coherent ? GL_MAP_COHERENT_BIT : 0);
		EXPECT_EQ(calls.storage, flags);
		EXPECT_EQ(calls.access, flags | (coherent ? 0 : GL_MAP_FLUSH_EXPLICIT_BIT));

		int writes = 0;
		auto write = [&](u32 offset, u32 size) {
			const auto mapping = buffer->Map(16, size);
			EXPECT_EQ(mapping.buffer_offset, offset);
			EXPECT_EQ(mapping.pointer, calls.bytes + offset);
			buffer->Unmap(size);
			++writes;
			EXPECT_EQ(calls.flushes, coherent ? 0 : writes);
			if (!coherent)
			{
				EXPECT_EQ(calls.offset, offset);
				EXPECT_EQ(calls.length, size);
			}
		};
		write(0, 237);
		write(240, 16);
		EXPECT_EQ(calls.waits, 0);
		write(0, 7);
		EXPECT_EQ(calls.waits, 1);
		EXPECT_GT(calls.created, calls.waits);
		EXPECT_EQ(calls.deleted, calls.waits);
		buffer.reset();
		EXPECT_EQ(calls.deleted, calls.created);
	}
} // namespace

TEST(GLStreamBuffer, CoherentWrap)
{
	CheckMapping(true);
}

TEST(GLStreamBuffer, ExplicitFlushWrap)
{
	CheckMapping(false);
}
