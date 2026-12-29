// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

import java.nio.file.Files;
import java.nio.file.Path;
import java.util.TreeSet;
import org.junit.jupiter.api.Test;

// Discover the JUnit methods on the build machine. Direct calls in the image avoid registering
// whole test packages for reflection, which could mask missing registrations in the app.
class NativeTests {
    public static void main(String[] args) throws Exception {
        var out = Path.of(args[0]);
        var classes = Path.of(args[1]);
        var tests = new TreeSet<String>();
        try (var files = Files.walk(classes)) {
            for (var file : files.filter(f -> f.toString().endsWith("Test.class")).toList()) {
                String name = classes.relativize(file).toString().replace('/', '.').replaceFirst("\\.class$", "");
                var type = Class.forName(name, false, NativeTests.class.getClassLoader());
                for (var method : type.getDeclaredMethods()) {
                    if (method.isAnnotationPresent(Test.class))
                        tests.add(name + "." + method.getName());
                }
            }
        }
        if (tests.isEmpty())
            throw new IllegalStateException("No screen tests found");
        Files.write(out.resolve("tests"), tests);
        try (var source = Files.newBufferedWriter(out.resolve("RunTest.java"))) {
            source.write("public class RunTest { public static void main(String[] args) { try { switch(args[0]) {\n");
            for (String test : tests) {
                int dot = test.lastIndexOf('.');
                source.write("case \"" + test + "\" -> new " + test.substring(0, dot) + "()" + test.substring(dot) + "();\n");
            }
            source.write("default -> throw new IllegalArgumentException(args[0]); } System.exit(0); } catch (Throwable t) { t.printStackTrace(); System.exit(1); } } }\n");
        }
    }
}
