// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

// The EyeToy on Android: one of the device's cameras through the NDK's camera2, each frame
// turned upright and cut to the size the game asks for, then encoded the way cam-macos.mm
// encodes it.

#include "cam-android.h"
#include "cam-jpeg.h"
#include "jo_mpeg.h"
#include "videodev.h"

#include "common/Console.h"
#include "common/Threading.h"

#include <camera/NdkCameraCaptureSession.h>
#include <camera/NdkCameraDevice.h>
#include <camera/NdkCameraManager.h>
#include <camera/NdkCameraMetadata.h>
#include <media/NdkImage.h>
#include <media/NdkImageReader.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

namespace usb_eyetoy
{
	namespace android_api
	{
		static std::atomic<int> s_display_rotation{0};
		static std::atomic<void (*)()> s_access_wanted{nullptr};

		void SetDisplayRotation(int degrees)
		{
			s_display_rotation.store((((degrees / 90) % 4) + 4) % 4 * 90, std::memory_order_relaxed);
		}

		void SetAccessWantedCallback(void (*callback)())
		{
			s_access_wanted.store(callback, std::memory_order_relaxed);
		}

		/// Whether a camera gives a colour picture. A depth sensor is listed as a camera too.
		static bool GivesPictures(const ACameraMetadata* chars)
		{
			ACameraMetadata_const_entry entry = {};
			if (ACameraMetadata_getConstEntry(chars, ACAMERA_REQUEST_AVAILABLE_CAPABILITIES, &entry) != ACAMERA_OK)
				return true;
			for (uint32_t i = 0; i < entry.count; i++)
			{
				if (entry.data.u8[i] == ACAMERA_REQUEST_AVAILABLE_CAPABILITIES_BACKWARD_COMPATIBLE)
					return true;
			}
			return false;
		}

		static std::vector<CameraInfo> ListCameras(ACameraManager* manager)
		{
			std::vector<CameraInfo> cameras;
			ACameraIdList* ids = nullptr;
			if (ACameraManager_getCameraIdList(manager, &ids) != ACAMERA_OK || !ids)
				return cameras;
			for (int i = 0; i < ids->numCameras; i++)
			{
				const char* id = ids->cameraIds[i];
				ACameraMetadata* chars = nullptr;
				if (!id || ACameraManager_getCameraCharacteristics(manager, id, &chars) != ACAMERA_OK || !chars)
					continue;
				if (GivesPictures(chars))
				{
					CameraInfo camera{id, FACING_EXTERNAL, 0};
					ACameraMetadata_const_entry entry = {};
					if (ACameraMetadata_getConstEntry(chars, ACAMERA_LENS_FACING, &entry) == ACAMERA_OK && entry.count > 0)
						camera.facing = entry.data.u8[0];
					if (ACameraMetadata_getConstEntry(chars, ACAMERA_SENSOR_ORIENTATION, &entry) == ACAMERA_OK && entry.count > 0)
						camera.orientation = entry.data.i32[0];
					cameras.push_back(std::move(camera));
				}
				ACameraMetadata_free(chars);
			}
			ACameraManager_deleteCameraIdList(ids);
			return cameras;
		}

		std::vector<CameraInfo> ListCameras()
		{
			ACameraManager* manager = ACameraManager_create();
			if (!manager)
				return {};
			std::vector<CameraInfo> cameras = ListCameras(manager);
			ACameraManager_delete(manager);
			return cameras;
		}

		/// The sizes a camera streams YUV at.
		static std::vector<std::pair<int, int>> StreamSizes(const ACameraMetadata* chars)
		{
			std::vector<std::pair<int, int>> sizes;
			ACameraMetadata_const_entry entry = {};
			if (ACameraMetadata_getConstEntry(chars, ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS, &entry) != ACAMERA_OK)
				return sizes;
			// Four numbers each: format, width, height, and whether it is an input.
			for (uint32_t i = 0; i + 3 < entry.count; i += 4)
			{
				if (entry.data.i32[i] == AIMAGE_FORMAT_YUV_420_888 &&
					entry.data.i32[i + 3] == ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS_OUTPUT)
				{
					sizes.emplace_back(entry.data.i32[i + 1], entry.data.i32[i + 2]);
				}
			}
			return sizes;
		}

		static const char* FacingName(int facing)
		{
			switch (facing)
			{
				case FACING_FRONT:
					return "Front";
				case FACING_BACK:
					return "Back";
				default:
					return "External";
			}
		}

		class NdkCapture final : public VideoDevice
		{
		public:
			~NdkCapture() override { Close(); }

			int Open(int width, int height, FrameFormat format, int mirror) override;
			int Close() override;
			int GetImage(uint8_t* buf, size_t len) override;
			void SetMirroring(bool state) override { m_mirroring.store(state, std::memory_order_relaxed); }
			int Reset() override { return 0; }

		private:
			/// StartCamera's answer when the device lists no camera. The NDK's own are 0 and below.
			static constexpr camera_status_t NO_CAMERA = static_cast<camera_status_t>(1);

			void Run();
			camera_status_t StartCamera();
			void StopCamera();
			void Lost();
			void Convert(AImage* image);
			void Encode();

			static void OnImage(void* context, AImageReader* reader);
			static void OnDisconnected(void* context, ACameraDevice* device);
			static void OnError(void* context, ACameraDevice* device, int error);
			static void OnSessionState(void* context, ACameraCaptureSession* session) {}

			// What the game asked for, fixed from Open to Close.
			int m_width = 0;
			int m_height = 0;
			FrameFormat m_format = format_mpeg;
			std::string m_wanted;
			std::atomic<bool> m_mirroring{false};

			// The worker that opens the camera, and opens it again after losing it: to another app,
			// or to Android while this one was in the background.
			std::thread m_thread;
			std::mutex m_state_mutex;
			std::condition_variable m_state_cv;
			bool m_stop = false;
			bool m_lost = false;
			// Whether a frame came through since the camera was last opened.
			std::atomic<bool> m_delivered{false};

			// The open camera, touched by the worker only.
			ACameraManager* m_manager = nullptr;
			ACameraDevice* m_device = nullptr;
			AImageReader* m_reader = nullptr;
			ACaptureSessionOutputContainer* m_outputs = nullptr;
			ACaptureSessionOutput* m_output = nullptr;
			ACameraOutputTarget* m_target = nullptr;
			ACaptureRequest* m_request = nullptr;
			ACameraCaptureSession* m_session = nullptr;
			int m_facing = FACING_FRONT;
			int m_orientation = 0;

			// The reader's thread converts each frame while the reader is active. Deleting the
			// reader stops that thread under the reader's own lock, so the frame being converted
			// has to finish before it, and no other may start.
			std::mutex m_reader_mutex;
			bool m_reader_active = false;
			std::vector<u8> m_rgb;
			std::vector<u8> m_encoded;

			// The newest frame, encoded, until the game takes it.
			std::mutex m_frame_mutex;
			std::vector<u8> m_frame;
		};

		int NdkCapture::Open(int width, int height, FrameFormat format, int mirror)
		{
			Close();
			if (width <= 0 || height <= 0)
				return -1;

			// Everything that waits on the camera service happens on the worker, not on the CPU thread.
			m_width = width;
			m_height = height;
			m_format = format;
			m_wanted = mHostDevice;
			m_mirroring.store(mirror != 0, std::memory_order_relaxed);
			m_stop = false;
			m_lost = false;
			m_delivered.store(false, std::memory_order_relaxed);
			m_thread = std::thread(&NdkCapture::Run, this);
			return 0;
		}

		int NdkCapture::Close()
		{
			if (m_thread.joinable())
			{
				{
					std::lock_guard lock(m_state_mutex);
					m_stop = true;
				}
				m_state_cv.notify_all();
				m_thread.join();
			}
			std::lock_guard lock(m_frame_mutex);
			m_frame.clear();
			return 0;
		}

		int NdkCapture::GetImage(uint8_t* buf, size_t len)
		{
			std::lock_guard lock(m_frame_mutex);
			const size_t length = std::min(len, m_frame.size());
			if (length > 0)
				std::memcpy(buf, m_frame.data(), length);
			m_frame.clear();
			return static_cast<int>(length);
		}

		void NdkCapture::Run()
		{
			Threading::SetNameOfCurrentThread("EyeToy Camera");
			bool asked = false;
			// One line in the log each time the camera stops working, rather than one a second.
			bool reported = false;
			std::unique_lock lock(m_state_mutex);
			while (!m_stop)
			{
				lock.unlock();
				const camera_status_t status = StartCamera();
				lock.lock();
				if (status == ACAMERA_OK)
				{
					m_state_cv.wait(lock, [this] { return m_stop || m_lost; });
					lock.unlock();
					StopCamera();
					lock.lock();
					if (m_stop)
						break;
					m_lost = false;
					if (m_delivered.exchange(false, std::memory_order_relaxed))
						reported = false;
					if (!reported)
					{
						Console.Warning("(EyeToy) Lost the camera, opening it again");
						reported = true;
					}
				}
				else
				{
					if (!reported)
					{
						if (status == NO_CAMERA)
							Console.Warning("(EyeToy) This device lists no camera, looking again every second");
						else
							Console.Warning("(EyeToy) Could not open the camera (%d), trying again", static_cast<int>(status));
						reported = true;
					}
					// The app asks for the permission once each time the game starts the camera.
					if (status == ACAMERA_ERROR_PERMISSION_DENIED && !asked)
					{
						asked = true;
						if (void (*wanted)() = s_access_wanted.load(std::memory_order_relaxed))
						{
							lock.unlock();
							wanted();
							lock.lock();
						}
					}
				}
				m_state_cv.wait_for(lock, std::chrono::seconds(1), [this] { return m_stop; });
			}
		}

		camera_status_t NdkCapture::StartCamera()
		{
			m_manager = ACameraManager_create();
			if (!m_manager)
				return ACAMERA_ERROR_UNKNOWN;

			const std::vector<CameraInfo> cameras = ListCameras(m_manager);
			const CameraInfo* camera = PickCamera(cameras, m_wanted);
			if (!camera)
			{
				StopCamera();
				return NO_CAMERA;
			}
			if (!m_wanted.empty() && camera->id != m_wanted)
			{
				Console.Warning("(EyeToy) Camera '%s' is not here, using the %s camera ('%s')", m_wanted.c_str(),
					FacingName(camera->facing), camera->id.c_str());
			}
			m_facing = camera->facing;
			m_orientation = camera->orientation;

			std::pair<int, int> size{0, 0};
			ACameraMetadata* chars = nullptr;
			if (ACameraManager_getCameraCharacteristics(m_manager, camera->id.c_str(), &chars) == ACAMERA_OK && chars)
			{
				const int rotation = UprightRotation(m_facing, m_orientation, s_display_rotation.load(std::memory_order_relaxed));
				size = PickStreamSize(StreamSizes(chars), m_width, m_height, rotation % 180 != 0);
				ACameraMetadata_free(chars);
			}
			if (size.first == 0)
				size = {640, 480};

			if (AImageReader_new(size.first, size.second, AIMAGE_FORMAT_YUV_420_888, 3, &m_reader) != AMEDIA_OK || !m_reader)
			{
				m_reader = nullptr;
				StopCamera();
				return ACAMERA_ERROR_UNKNOWN;
			}
			{
				std::lock_guard lock(m_reader_mutex);
				m_reader_active = true;
			}
			AImageReader_ImageListener listener = {this, &NdkCapture::OnImage};
			ANativeWindow* window = nullptr;
			if (AImageReader_setImageListener(m_reader, &listener) != AMEDIA_OK ||
				AImageReader_getWindow(m_reader, &window) != AMEDIA_OK || !window)
			{
				StopCamera();
				return ACAMERA_ERROR_UNKNOWN;
			}

			ACameraDevice_StateCallbacks device_callbacks = {this, &NdkCapture::OnDisconnected, &NdkCapture::OnError};
			camera_status_t status = ACameraManager_openCamera(m_manager, camera->id.c_str(), &device_callbacks, &m_device);
			if (status == ACAMERA_OK)
				status = ACaptureSessionOutputContainer_create(&m_outputs);
			if (status == ACAMERA_OK)
				status = ACaptureSessionOutput_create(window, &m_output);
			if (status == ACAMERA_OK)
				status = ACaptureSessionOutputContainer_add(m_outputs, m_output);
			if (status == ACAMERA_OK)
				status = ACameraOutputTarget_create(window, &m_target);
			if (status == ACAMERA_OK)
				status = ACameraDevice_createCaptureRequest(m_device, TEMPLATE_PREVIEW, &m_request);
			if (status == ACAMERA_OK)
				status = ACaptureRequest_addTarget(m_request, m_target);
			if (status == ACAMERA_OK)
			{
				ACameraCaptureSession_stateCallbacks session_callbacks = {
					this, &NdkCapture::OnSessionState, &NdkCapture::OnSessionState, &NdkCapture::OnSessionState};
				status = ACameraDevice_createCaptureSession(m_device, m_outputs, &session_callbacks, &m_session);
			}
			if (status == ACAMERA_OK)
				status = ACameraCaptureSession_setRepeatingRequest(m_session, nullptr, 1, &m_request, nullptr);
			if (status != ACAMERA_OK)
			{
				StopCamera();
				return status;
			}

			Console.WriteLn("(EyeToy) %s camera ('%s') on, %dx%d for %dx%d frames", FacingName(m_facing), camera->id.c_str(),
				size.first, size.second, m_width, m_height);
			return ACAMERA_OK;
		}

		void NdkCapture::StopCamera()
		{
			if (m_session)
			{
				ACameraCaptureSession_stopRepeating(m_session);
				ACameraCaptureSession_close(m_session);
				m_session = nullptr;
			}
			if (m_request)
			{
				ACaptureRequest_free(m_request);
				m_request = nullptr;
			}
			if (m_target)
			{
				ACameraOutputTarget_free(m_target);
				m_target = nullptr;
			}
			if (m_outputs)
			{
				if (m_output)
					ACaptureSessionOutputContainer_remove(m_outputs, m_output);
				ACaptureSessionOutputContainer_free(m_outputs);
				m_outputs = nullptr;
			}
			if (m_output)
			{
				ACaptureSessionOutput_free(m_output);
				m_output = nullptr;
			}
			// Closing waits for the camera's callbacks to stop, and no frame reaches the reader after it.
			if (m_device)
			{
				ACameraDevice_close(m_device);
				m_device = nullptr;
			}
			if (m_reader)
			{
				{
					std::lock_guard lock(m_reader_mutex);
					m_reader_active = false;
				}
				AImageReader_delete(m_reader);
				m_reader = nullptr;
			}
			if (m_manager)
			{
				ACameraManager_delete(m_manager);
				m_manager = nullptr;
			}
		}

		void NdkCapture::Lost()
		{
			{
				std::lock_guard lock(m_state_mutex);
				m_lost = true;
			}
			m_state_cv.notify_all();
		}

		void NdkCapture::OnDisconnected(void* context, ACameraDevice* device)
		{
			Console.Warning("(EyeToy) The camera was disconnected");
			static_cast<NdkCapture*>(context)->Lost();
		}

		void NdkCapture::OnError(void* context, ACameraDevice* device, int error)
		{
			Console.Warning("(EyeToy) The camera stopped with error %d", error);
			static_cast<NdkCapture*>(context)->Lost();
		}

		void NdkCapture::OnImage(void* context, AImageReader* reader)
		{
			NdkCapture* self = static_cast<NdkCapture*>(context);
			std::lock_guard lock(self->m_reader_mutex);
			if (!self->m_reader_active)
				return;
			AImage* image = nullptr;
			if (AImageReader_acquireLatestImage(reader, &image) != AMEDIA_OK || !image)
				return;
			self->Convert(image);
			AImage_delete(image);
		}

		void NdkCapture::Convert(AImage* image)
		{
			int32_t width = 0;
			int32_t height = 0;
			if (AImage_getWidth(image, &width) != AMEDIA_OK || AImage_getHeight(image, &height) != AMEDIA_OK)
				return;
			// Whole chroma samples only. Camera sizes are even anyway.
			width &= ~1;
			height &= ~1;
			if (width <= 0 || height <= 0)
				return;

			YuvPlane planes[3];
			for (int i = 0; i < 3; i++)
			{
				uint8_t* data = nullptr;
				int length = 0;
				int32_t row_stride = 0;
				int32_t pixel_stride = 0;
				if (AImage_getPlaneData(image, i, &data, &length) != AMEDIA_OK ||
					AImage_getPlaneRowStride(image, i, &row_stride) != AMEDIA_OK ||
					AImage_getPlanePixelStride(image, i, &pixel_stride) != AMEDIA_OK)
				{
					return;
				}
				planes[i] = {data, static_cast<size_t>(std::max(length, 0)), row_stride, pixel_stride};
			}
			if (!PlaneCovers(planes[0], width, height) || !PlaneCovers(planes[1], width / 2, height / 2) ||
				!PlaneCovers(planes[2], width / 2, height / 2))
			{
				return;
			}

			const int rotation = UprightRotation(m_facing, m_orientation, s_display_rotation.load(std::memory_order_relaxed));
			m_rgb.resize(static_cast<size_t>(m_width) * static_cast<size_t>(m_height) * 3);
			YuvToUprightRgb(planes[0], planes[1], planes[2], width, height, rotation, m_rgb.data(), m_width, m_height);
			Encode();
		}

		void NdkCapture::Encode()
		{
			const size_t rgb_size = static_cast<size_t>(m_width) * static_cast<size_t>(m_height) * 3;
			if (m_format == format_mpeg)
			{
				m_encoded.resize(rgb_size);
				const size_t length = jo_write_mpeg(m_encoded.data(), m_rgb.data(), m_width, m_height, JO_RGB24,
					m_mirroring.load(std::memory_order_relaxed) ? JO_FLIP_X : JO_NONE, JO_NONE);
				m_encoded.resize(length);
			}
			else if (m_format == format_jpeg)
			{
				// CompressCamJPEG writes into the room the vector already has.
				m_encoded.resize(rgb_size);
				if (!CompressCamJPEG(&m_encoded, m_rgb.data(), m_width, m_height, 80))
					m_encoded.clear();
			}
			else if (m_format == format_yuv400)
			{
				// An 80x64 brightness sample, every fourth pixel in 8x8 blocks, as cam-macos.mm takes it.
				m_encoded.resize(80 * 64);
				size_t pos = 0;
				for (int my = 0; my < 8; my++)
				{
					for (int mx = 0; mx < 10; mx++)
					{
						for (int y = 0; y < 8; y++)
						{
							for (int x = 0; x < 8; x++)
							{
								const int src_x = 4 * (8 * mx + x);
								const int src_y = 4 * (8 * my + y);
								if (src_x >= m_width || src_y >= m_height)
								{
									m_encoded[pos++] = 0x01;
									continue;
								}
								const u8* src = m_rgb.data() + (static_cast<size_t>(src_y) * static_cast<size_t>(m_width) +
								                                   static_cast<size_t>(src_x)) * 3;
								m_encoded[pos++] = static_cast<u8>(0.299f * src[0] + 0.587f * src[1] + 0.114f * src[2]);
							}
						}
					}
				}
			}
			else
			{
				m_encoded.clear();
			}

			m_delivered.store(true, std::memory_order_relaxed);
			std::lock_guard lock(m_frame_mutex);
			m_frame.swap(m_encoded);
		}
	} // namespace android_api

	std::unique_ptr<VideoDevice> VideoDevice::CreateInstance()
	{
		return std::make_unique<android_api::NdkCapture>();
	}

	std::vector<std::pair<std::string, std::string>> VideoDevice::GetDeviceList()
	{
		std::vector<std::pair<std::string, std::string>> devices;
		for (const android_api::CameraInfo& camera : android_api::ListCameras())
			devices.emplace_back(camera.id, std::string(android_api::FacingName(camera.facing)) + " camera (" + camera.id + ")");
		return devices;
	}
} // namespace usb_eyetoy
