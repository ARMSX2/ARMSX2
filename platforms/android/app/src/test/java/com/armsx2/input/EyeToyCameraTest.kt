package com.armsx2.input

import com.armsx2.input.EyeToyCamera.BACK
import com.armsx2.input.EyeToyCamera.Camera
import com.armsx2.input.EyeToyCamera.EXTERNAL
import com.armsx2.input.EyeToyCamera.FRONT
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

/**
 * JVM tests for the EyeToy's camera picker: the list native sends, the order it is shown in, what
 * each camera is called, and which one the EyeToy opens, which has to be the one native opens
 * (cam-android-util.h's PickCamera).
 */
class EyeToyCameraTest {
    @Test
    fun readsNativesList() {
        assertEquals(
            listOf(Camera("0", BACK), Camera("1", FRONT), Camera("device@1.0/7", EXTERNAL)),
            EyeToyCamera.parse("0\t1\n1\t0\ndevice@1.0/7\t2\n"),
        )
    }

    @Test
    fun skipsLinesItCannotRead() {
        assertEquals(listOf(Camera("3", BACK)), EyeToyCamera.parse("\n\t0\nnofacing\n2\tback\n3\t1"))
        assertEquals(emptyList<Camera>(), EyeToyCamera.parse(""))
    }

    @Test
    fun frontThenBackThenExternalInAndroidsOrder() {
        val listed = listOf(Camera("0", BACK), Camera("9", EXTERNAL), Camera("1", FRONT), Camera("2", BACK), Camera("5", 7))
        assertEquals(listOf("1", "0", "2", "9", "5"), EyeToyCamera.order(listed).map { it.id })
    }

    @Test
    fun opensThePickedCameraWhileItIsThere() {
        val cameras = EyeToyCamera.order(listOf(Camera("0", BACK), Camera("1", FRONT)))
        assertEquals("0", EyeToyCamera.effective(cameras, "0")?.id)
        assertEquals("1", EyeToyCamera.effective(cameras, "1")?.id)
    }

    @Test
    fun otherwiseTheFrontCameraThenTheBackOne() {
        assertEquals("1", EyeToyCamera.effective(EyeToyCamera.order(listOf(Camera("0", BACK), Camera("1", FRONT))), "")?.id)
        // A USB camera that was picked and is unplugged now
        assertEquals("1", EyeToyCamera.effective(EyeToyCamera.order(listOf(Camera("0", BACK), Camera("1", FRONT))), "7")?.id)
        assertEquals("0", EyeToyCamera.effective(EyeToyCamera.order(listOf(Camera("7", EXTERNAL), Camera("0", BACK))), "")?.id)
        assertEquals("7", EyeToyCamera.effective(EyeToyCamera.order(listOf(Camera("7", EXTERNAL))), "")?.id)
        assertNull(EyeToyCamera.effective(emptyList(), ""))
    }

    @Test
    fun namesNumberedOnlyWhereThereIsMoreThanOneOfAKind() {
        val cameras = EyeToyCamera.order(listOf(Camera("0", BACK), Camera("1", FRONT), Camera("2", BACK), Camera("9", EXTERNAL)))
        assertEquals(
            listOf("Front", "Back 1", "Back 2", "USB"),
            EyeToyCamera.labels(cameras, "Front", "Back", "USB"),
        )
        assertEquals(listOf("Front", "Back"), EyeToyCamera.labels(listOf(Camera("1", FRONT), Camera("0", BACK)), "Front", "Back", "USB"))
    }
}
