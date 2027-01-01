package com.armsx2.input

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.hardware.usb.UsbConstants
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbDeviceConnection
import android.hardware.usb.UsbInterface
import android.hardware.usb.UsbManager
import android.hardware.usb.UsbRequest
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.util.Log
import kr.co.iefriends.pcsx2.NativeApp
import java.nio.ByteBuffer

/**
 * Real PS2 Buzz controllers, read straight from USB into the emulated one.
 *
 * All four buzzers are one USB joystick with 20 buttons. Android names only 16 joystick buttons and
 * gives the whole device one player slot, so through the input API buzzers 2 to 4 cannot be told
 * apart. The USB report has every button, so it is copied onto the emulated Buzz controller as is.
 *
 * Only active while a USB port is set to the Buzz controller. Reading needs the interface claimed,
 * so until then the buzzers stay an ordinary Android controller. The first controller found drives
 * the first port set to Buzz, a second one the other port (eight players).
 */
object BuzzUsb {
    private const val TAG = "ARMSX2Buzz"
    private const val VENDOR_SONY = 0x054C
    // Wired, and the wireless set's receiver.
    private val PRODUCTS = setOf(0x0002, 0x1000)
    private const val BUZZ_TYPE = "BuzzDevice"
    private const val ACTION_PERMISSION = "com.armsx2.action.USB_BUZZ_PERMISSION"

    private val main = Handler(Looper.getMainLooper())
    private var appContext: Context? = null
    private var receiver: BroadcastReceiver? = null
    // All of these are touched on the main thread only.
    private val readers = linkedMapOf<String, Reader>()
    private val skipped = mutableSetOf<String>()
    private var pending: String? = null

    /** Look for buzzers and follow attach and detach. Safe to call repeatedly. */
    fun start(ctx: Context) {
        val app = ctx.applicationContext
        appContext = app
        if (receiver == null) {
            val r = object : BroadcastReceiver() {
                override fun onReceive(context: Context, intent: Intent) {
                    if (intent.action == ACTION_PERMISSION) {
                        val granted = intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false)
                        // Do not ask again until it is plugged in again or the port is picked again.
                        if (!granted) pending?.let(skipped::add)
                        pending = null
                    }
                    refresh()
                }
            }
            val filter = IntentFilter().apply {
                addAction(ACTION_PERMISSION)
                addAction(UsbManager.ACTION_USB_DEVICE_ATTACHED)
                addAction(UsbManager.ACTION_USB_DEVICE_DETACHED)
            }
            runCatching {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                    app.registerReceiver(r, filter, Context.RECEIVER_NOT_EXPORTED)
                } else {
                    @Suppress("UnspecifiedRegisterReceiverFlag")
                    app.registerReceiver(r, filter)
                }
                receiver = r
            }
        }
        main.post { refresh() }
    }

    /** A USB port was set to another device. */
    fun portsChanged() {
        main.post {
            skipped.clear()
            refresh()
        }
    }

    private fun refresh() {
        val ctx = appContext ?: return
        val usb = ctx.getSystemService(Context.USB_SERVICE) as? UsbManager ?: return
        val devices = usb.deviceList.values
            .filter { it.vendorId == VENDOR_SONY && it.productId in PRODUCTS }
            .sortedBy { it.deviceId }
        val names = devices.map { it.deviceName }
        skipped.retainAll(names.toSet())
        if (pending !in names) pending = null

        val ports = (0..1).filter { UsbDevices.storedType(it) == BUZZ_TYPE }
        val wanted = devices.zip(ports).associate { (device, port) -> device.deviceName to port }
        for ((name, reader) in readers.toMap()) {
            if (wanted[name] != reader.port) {
                readers.remove(name)
                reader.close()
            }
        }

        for (device in devices) {
            val name = device.deviceName
            val port = wanted[name] ?: continue
            if (name in readers || name in skipped) continue
            if (!usb.hasPermission(device)) {
                if (pending == null) ask(ctx, usb, device)
                continue
            }
            val reader = runCatching { open(usb, device, port) }.getOrNull()
            if (reader == null) {
                Log.w(TAG, "could not open ${device.productName}")
                skipped.add(name)
                continue
            }
            readers[name] = reader
            reader.start()
            Log.i(TAG, "${device.productName} drives USB port ${port + 1}")
        }
    }

    private fun ask(ctx: Context, usb: UsbManager, device: UsbDevice) {
        val flags = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) PendingIntent.FLAG_MUTABLE else 0
        val intent = PendingIntent.getBroadcast(
            ctx, device.deviceId, Intent(ACTION_PERMISSION).setPackage(ctx.packageName), flags,
        )
        pending = device.deviceName
        if (runCatching { usb.requestPermission(device, intent) }.isFailure) {
            pending = null
            skipped.add(device.deviceName)
        }
    }

    private fun open(usb: UsbManager, device: UsbDevice, port: Int): Reader? {
        val iface = (0 until device.interfaceCount).map(device::getInterface)
            .firstOrNull { it.interfaceClass == UsbConstants.USB_CLASS_HID } ?: return null
        val endpoint = (0 until iface.endpointCount).map(iface::getEndpoint).firstOrNull {
            it.direction == UsbConstants.USB_DIR_IN && it.type == UsbConstants.USB_ENDPOINT_XFER_INT
        } ?: return null
        val connection = usb.openDevice(device) ?: return null
        val request = UsbRequest()
        if (connection.claimInterface(iface, true) && request.initialize(connection, endpoint)) {
            return Reader(connection, iface, request, endpoint.maxPacketSize, port)
        }
        runCatching { request.close() }
        runCatching { connection.releaseInterface(iface) }
        connection.close()
        return null
    }

    /** Copies one controller's reports to emulated USB port [port] until closed or unplugged. */
    private class Reader(
        private val connection: UsbDeviceConnection,
        private val iface: UsbInterface,
        private val request: UsbRequest,
        packetSize: Int,
        val port: Int,
    ) {
        private val buffer = ByteBuffer.allocateDirect(maxOf(packetSize, BuzzReport.MIN_SIZE))
        private val report = ByteArray(buffer.capacity())
        @Volatile private var active = true

        fun start() {
            Thread(::run, "BuzzUsb-$port").start()
        }

        private fun run() {
            var held = 0
            try {
                while (active) {
                    buffer.clear()
                    if (!request.queue(buffer)) break
                    if (connection.requestWait() !== request) break
                    val size = buffer.position()
                    buffer.flip()
                    buffer.get(report, 0, size)
                    val now = BuzzReport.buttons(report, size) ?: continue
                    send(held, now)
                    held = now
                }
            } catch (e: Exception) {
                if (active) Log.w(TAG, "reading stopped", e)
            } finally {
                // Nothing may stay held when the buzzers are gone.
                send(held, 0)
                runCatching { request.close() }
                runCatching { connection.releaseInterface(iface) }
                runCatching { connection.close() }
                Log.i(TAG, "USB port ${port + 1} released")
            }
        }

        // Despite its name this native call sets any control of the device in the port by its id.
        private fun send(before: Int, after: Int) = BuzzReport.changes(before, after) { bind, pressed ->
            NativeApp.usbLightgunButton(port, bind, pressed)
        }

        /** Wakes the thread, which then cleans up. */
        fun close() {
            active = false
            runCatching { request.cancel() }
        }
    }
}
