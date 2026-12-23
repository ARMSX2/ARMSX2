// SPDX-FileCopyrightText: 2026 ARMSX2 Contributors
// SPDX-License-Identifier: GPL-3.0+

import java.io.*;
import java.lang.classfile.*;
import java.lang.classfile.attribute.*;
import java.lang.classfile.constantpool.*;
import java.lang.constant.*;
import java.lang.reflect.AccessFlag;
import java.nio.file.*;
import java.util.*;
import java.util.jar.*;
import java.util.zip.*;

/**
 * Makes the small set of android.* classes the app needs off Android, from a jar of Android's own source.
 *
 *   copy <out.jar> <list> <source.jar>
 *       Copies the classes named in <list> with their nested classes. Native methods get an empty body, since there is no
 *       Android runtime behind them. A line "open <class>" also gives the abstract methods an empty body.
 *   stub <out.jar> <source.jar>[:<source.jar>...] <compiled classes dir or jar>...
 *       Finds every class the compiled code names that is in a source jar and in none of the compiled inputs, and writes it
 *       with empty methods. Interfaces, enums and annotations are copied as they are. Only members that some compiled
 *       code names are kept, so the result holds no Android code beyond names and signatures.
 *   check <classes dir or jar>...
 *       Lists the methods and fields of android.* that the inputs name and no input has. Any is a crash waiting to happen.
 *   fake <out dir> <class name> <classes dir> <Java class>...
 *       Rewrites classes so that each native method calls the static method call(String name, String returnType,
 *       Object[] arguments) of <class name>, which gives back a value of that type: the tests run without the emulator.
 *
 * An empty method returns null, 0 or false, or "this" where it returns its own class, so chained builder calls work.
 */
public class AndroidClasses {
	static final ClassFile CF = ClassFile.of(ClassFile.StackMapsOption.DROP_STACK_MAPS, ClassFile.DebugElementsOption.DROP_DEBUG);
	// Stubs and copies are written for a class-file version that needs no stack maps for straight-line code.
	static final ClassFile CFK = ClassFile.of(ClassFile.DebugElementsOption.DROP_DEBUG);

	public static void main(String[] a) throws Exception {
		switch (a[0]) {
			case "copy" -> copy(Path.of(a[1]), Path.of(a[2]), Path.of(a[3]));
			case "stub" -> stub(Path.of(a[1]), a[2].split(":"), Arrays.copyOfRange(a, 3, a.length));
			case "check" -> check(Arrays.copyOfRange(a, 1, a.length));
			case "fake" -> {
				for (String name : Arrays.copyOfRange(a, 4, a.length)) {
					Path file = Path.of(name.replace('.', '/') + ".class"), out = Path.of(a[1]).resolve(file);
					Files.createDirectories(out.getParent());
					Files.write(out, redirected(Files.readAllBytes(Path.of(a[3]).resolve(file)), ClassDesc.of(a[2])));
				}
			}
			default -> throw new IllegalArgumentException(a[0]);
		}
	}

	static void copy(Path out, Path list, Path source) throws Exception {
		try (ZipFile zip = new ZipFile(source.toFile()); Jar jar = new Jar(out)) {
			Map<String, Boolean> wanted = new LinkedHashMap<>();
			for (String line : Files.readAllLines(list)) {
				String s = line.replaceAll("#.*", "").trim();
				if (!s.isEmpty()) wanted.put(s.replaceFirst("^open ", "").replace('.', '/'), s.startsWith("open "));
			}
			Set<String> found = new HashSet<>();
			for (ZipEntry e : Collections.list(zip.entries())) {
				if (!e.getName().endsWith(".class")) continue;
				String name = e.getName().substring(0, e.getName().length() - 6);
				String top = name.contains("$") ? name.substring(0, name.indexOf('$')) : name;
				Boolean open = wanted.containsKey(name) ? wanted.get(name) : wanted.get(top);
				if (open == null) continue;
				found.add(wanted.containsKey(name) ? name : top);
				jar.add(name, noNatives(zip.getInputStream(e).readAllBytes(), open && name.equals(top)));
			}
			wanted.keySet().removeAll(found);
			if (!wanted.isEmpty()) throw new IOException("not in " + source + ": " + wanted.keySet());
		}
	}

	/** Gives native methods, and with [open] the abstract ones, an empty body. Everything else is unchanged. */
	static byte[] noNatives(byte[] bytes, boolean open) {
		ClassModel cm = CFK.parse(bytes);
		return CFK.transformClass(cm, (cb, el) -> {
			if (el instanceof AccessFlags f && open) cb.withFlags(f.flagsMask() & ~ClassFile.ACC_ABSTRACT);
			else if (el instanceof MethodModel m && (m.flags().has(AccessFlag.NATIVE) || open && m.flags().has(AccessFlag.ABSTRACT)))
				cb.withMethodBody(m.methodName(), m.methodType(), m.flags().flagsMask() & ~(ClassFile.ACC_NATIVE | ClassFile.ACC_ABSTRACT),
					code -> neutral(code, m.methodTypeSymbol(), cm.thisClass().asSymbol(), m.flags().has(AccessFlag.STATIC)));
			else cb.with(el);
		});
	}

	static void neutral(CodeBuilder c, MethodTypeDesc type, ClassDesc owner, boolean isStatic) {
		ClassDesc r = type.returnType();
		TypeKind k = TypeKind.from(r);
		switch (k) {
			case VOID -> { }
			case LONG -> c.lconst_0();
			case FLOAT -> c.fconst_0();
			case DOUBLE -> c.dconst_0();
			case REFERENCE -> { if (!isStatic && r.equals(owner)) c.aload(0); else c.aconst_null(); }
			default -> c.iconst_0();
		}
		c.return_(k);
	}

	static void check(String[] inputs) throws Exception {
		Map<String, ClassModel> all = new HashMap<>();
		for (String in : inputs) {
			Path p = Path.of(in);
			if (Files.isDirectory(p)) {
				try (var walk = Files.walk(p)) {
					for (Path f : (Iterable<Path>) walk.filter(x -> x.toString().endsWith(".class"))::iterator) put(all, Files.readAllBytes(f));
				}
			} else try (ZipFile zip = new ZipFile(p.toFile())) {
				for (ZipEntry e : Collections.list(zip.entries())) if (e.getName().endsWith(".class")) put(all, zip.getInputStream(e).readAllBytes());
			}
		}
		Map<String, Set<String>> missing = new TreeMap<>();
		for (ClassModel cm : all.values()) for (PoolEntry e : cm.constantPool()) {
			if (!(e instanceof MemberRefEntry m) || !m.owner().asInternalName().startsWith("android/")) continue;
			String member = m.name().stringValue() + (e instanceof FieldRefEntry ? " " : "") + m.type().stringValue();
			if (!has(all, m.owner().asInternalName(), member))
				missing.computeIfAbsent(m.owner().asInternalName() + "." + member, k -> new TreeSet<>()).add(cm.thisClass().asInternalName());
		}
		missing.forEach((k, v) -> System.out.println("missing " + k + ", named by " + v));
		if (!missing.isEmpty()) System.exit(1);
	}

	static void put(Map<String, ClassModel> all, byte[] b) { ClassModel cm = CFK.parse(b); all.putIfAbsent(cm.thisClass().asInternalName(), cm); }

	/** Whether the class, or one it inherits from, declares the member. What Java itself provides counts as there. */
	static boolean has(Map<String, ClassModel> all, String owner, String member) {
		ClassModel cm = all.get(owner);
		if (cm == null) return owner.startsWith("java/") && inJava(owner, member);
		for (MethodModel m : cm.methods()) if (member.equals(m.methodName().stringValue() + m.methodType().stringValue())) return true;
		for (FieldModel f : cm.fields()) if (member.equals(f.fieldName().stringValue() + " " + f.fieldType().stringValue())) return true;
		if (cm.superclass().isPresent() && has(all, cm.superclass().get().asInternalName(), member)) return true;
		for (ClassEntry i : cm.interfaces()) if (has(all, i.asInternalName(), member)) return true;
		return false;
	}

	static boolean inJava(String owner, String member) {
		try {
			for (Class<?> c = Class.forName(owner.replace('/', '.')); c != null; c = c.getSuperclass()) {
				for (var m : c.getDeclaredMethods()) if (member.startsWith(m.getName() + "(")) return true;
				for (var i : c.getInterfaces()) for (var m : i.getMethods()) if (member.startsWith(m.getName() + "(")) return true;
			}
		} catch (ClassNotFoundException e) { }
		return false;
	}

	static byte[] redirected(byte[] bytes, ClassDesc to) {
		ClassModel cm = CFK.parse(bytes);
		return CFK.transformClass(cm, (cb, el) -> {
			if (!(el instanceof MethodModel m) || !m.flags().has(AccessFlag.NATIVE)) { cb.with(el); return; }
			MethodTypeDesc type = m.methodTypeSymbol();
			cb.withMethodBody(m.methodName(), m.methodType(), m.flags().flagsMask() & ~ClassFile.ACC_NATIVE, c -> {
				c.loadConstant(m.methodName().stringValue()).loadConstant(type.returnType().descriptorString());
				c.loadConstant(type.parameterCount()).anewarray(ConstantDescs.CD_Object);
				for (int i = 0; i < type.parameterCount(); i++) {
					ClassDesc p = type.parameterType(i);
					c.dup().loadConstant(i).loadLocal(TypeKind.from(p), c.parameterSlot(i));
					if (p.isPrimitive()) c.invokestatic(box(p), "valueOf", MethodTypeDesc.of(box(p), p));
					c.aastore();
				}
				c.invokestatic(to, "call", MethodTypeDesc.of(ConstantDescs.CD_Object, ConstantDescs.CD_String, ConstantDescs.CD_String, ConstantDescs.CD_Object.arrayType()));
				ClassDesc r = type.returnType();
				if (r.equals(ConstantDescs.CD_void)) c.pop().return_();
				else if (r.isPrimitive()) c.checkcast(box(r)).invokevirtual(box(r), r.displayName() + "Value", MethodTypeDesc.of(r)).return_(TypeKind.from(r));
				else c.checkcast(r).areturn();
			});
		});
	}

	static ClassDesc box(ClassDesc p) {
		return switch (p.descriptorString()) {
			case "I" -> ConstantDescs.CD_Integer;
			case "J" -> ConstantDescs.CD_Long;
			case "F" -> ConstantDescs.CD_Float;
			case "D" -> ConstantDescs.CD_Double;
			case "Z" -> ConstantDescs.CD_Boolean;
			case "B" -> ConstantDescs.CD_Byte;
			case "S" -> ConstantDescs.CD_Short;
			default -> ConstantDescs.CD_Character;
		};
	}

	static void stub(Path out, String[] sources, String[] inputs) throws Exception {
		Map<String, byte[]> source = new HashMap<>();
		Set<String> have = new HashSet<>(), members = new HashSet<>(), fields = new HashSet<>();
		Deque<String> work = new ArrayDeque<>();
		for (String s : sources) try (ZipFile zip = new ZipFile(s)) {
			for (ZipEntry e : Collections.list(zip.entries()))
				if (e.getName().endsWith(".class")) source.putIfAbsent(strip(e.getName()), zip.getInputStream(e).readAllBytes());
		}
		for (String in : inputs) {
			Path p = Path.of(in);
			if (Files.isDirectory(p)) {
				try (var walk = Files.walk(p)) {
					for (Path f : (Iterable<Path>) walk.filter(x -> x.toString().endsWith(".class"))::iterator) scan(Files.readAllBytes(f), have, work, members, fields);
				}
			} else if (Files.exists(p)) try (ZipFile zip = new ZipFile(p.toFile())) {
				for (ZipEntry e : Collections.list(zip.entries()))
					if (e.getName().endsWith(".class")) scan(zip.getInputStream(e).readAllBytes(), have, work, members, fields);
			}
		}
		TreeMap<String, byte[]> done = new TreeMap<>();
		while (!work.isEmpty()) {
			String n = work.pop();
			if (have.contains(n) || done.containsKey(n) || !source.containsKey(n)) continue;
			// Android's jar also has copies of libraries (org.json, SAX) that are here for real.
			if (!n.startsWith("android/") && !n.startsWith("com/android/") && !n.startsWith("org/webrtc/")) continue;
			ClassModel cm = CFK.parse(source.get(n));
			int f = cm.flags().flagsMask();
			cm.superclass().ifPresent(x -> work.push(x.asInternalName()));
			cm.interfaces().forEach(x -> work.push(x.asInternalName()));
			boolean isEnum = (f & ClassFile.ACC_ENUM) != 0;
			Set<String> objects = new HashSet<>(); // The types a static field can be given an object of.
			for (FieldModel x : cm.fields()) {
				String type = x.fieldTypeSymbol().isClassOrInterface() ? x.fieldType().stringValue().replaceAll("^L|;$", "") : "";
				if (have.contains(type) || !source.containsKey(type)) continue;
				if ((CFK.parse(source.get(type)).flags().flagsMask() & (ClassFile.ACC_INTERFACE | ClassFile.ACC_ENUM)) == 0) objects.add(type);
				if (fields.contains(x.fieldName().stringValue()) && objects.contains(type)) work.push(type);
			}
			byte[] b = isEnum ? noNatives(source.get(n), false) : empty(cm, members, fields, (f & ClassFile.ACC_INTERFACE) != 0, objects);
			done.put(n, b);
			if (isEnum) scan(b, new HashSet<>(), work, members, fields);
		}
		try (Jar jar = new Jar(out)) {
			for (var e : done.entrySet()) jar.add(e.getKey(), e.getValue());
		}
		System.out.println(done.size() + " stub classes in " + out.getFileName());
	}

	/** The class with the members somebody names and nothing in them. Its static objects are there, and as empty: Kotlin
	 *  does not take null for them. */
	static byte[] empty(ClassModel cm, Set<String> members, Set<String> fields, boolean isInterface, Set<String> objects) {
		ClassDesc self = cm.thisClass().asSymbol(), parent = cm.superclass().map(ClassEntry::asSymbol).orElse(ConstantDescs.CD_Object);
		return CF.build(self, cb -> {
			cb.withVersion(ClassFile.JAVA_21_VERSION, 0);
			// Nested classes are opened up: the flags that make them private live in an attribute that is not copied.
			cb.withFlags((cm.flags().flagsMask() | ClassFile.ACC_PUBLIC) & ~(isInterface ? 0 : ClassFile.ACC_ABSTRACT | ClassFile.ACC_FINAL));
			cb.withSuperclass(parent).withInterfaces(cm.interfaces());
			for (FieldModel f : cm.fields())
				if (fields.contains(f.fieldName().stringValue()) && !f.flags().has(AccessFlag.PRIVATE))
					cb.withField(f.fieldName(), f.fieldType(), x -> {
						x.withFlags((f.flags().flagsMask() | ClassFile.ACC_PUBLIC) & ~ClassFile.ACC_PROTECTED);
						f.findAttribute(java.lang.classfile.Attributes.constantValue()).ifPresent(x::with);
					});
			List<FieldModel> statics = isInterface ? List.of() : cm.fields().stream().filter(f -> f.flags().has(AccessFlag.STATIC) && !f.flags().has(AccessFlag.PRIVATE)
				&& fields.contains(f.fieldName().stringValue()) && objects.contains(f.fieldType().stringValue().replaceAll("^L|;$", ""))).toList();
			if (!statics.isEmpty()) cb.withMethodBody("<clinit>", ConstantDescs.MTD_void, ClassFile.ACC_STATIC, c -> {
				for (FieldModel f : statics)
					c.new_(f.fieldTypeSymbol()).dup().invokespecial(f.fieldTypeSymbol(), "<init>", ConstantDescs.MTD_void).putstatic(self, f.fieldName().stringValue(), f.fieldTypeSymbol());
				c.return_();
			});
			boolean plain = false;
			for (MethodModel m : cm.methods()) {
				String name = m.methodName().stringValue();
				boolean ctor = name.equals("<init>");
				if (name.equals("<clinit>") || m.flags().has(AccessFlag.SYNTHETIC)) continue;
				boolean isAbstract = m.flags().has(AccessFlag.ABSTRACT);
				if (!members.contains(name + m.methodType().stringValue()) && !(isAbstract && isInterface)) continue;
				if (ctor && m.methodType().stringValue().equals("()V")) plain = true;
				int flags = (m.flags().flagsMask() | ClassFile.ACC_PUBLIC) & ~(ClassFile.ACC_PRIVATE | ClassFile.ACC_PROTECTED | ClassFile.ACC_NATIVE | ClassFile.ACC_SYNCHRONIZED | ClassFile.ACC_FINAL);
				if (isAbstract && isInterface) { cb.withMethod(m.methodName(), m.methodType(), flags, x -> { }); continue; }
				cb.withMethodBody(m.methodName(), m.methodType(), flags & ~ClassFile.ACC_ABSTRACT, c -> {
					if (ctor) c.aload(0).invokespecial(parent, "<init>", ConstantDescs.MTD_void).return_();
					else neutral(c, m.methodTypeSymbol(), self, m.flags().has(AccessFlag.STATIC));
				});
			}
			if (!isInterface && !plain)
				cb.withMethodBody("<init>", ConstantDescs.MTD_void, ClassFile.ACC_PUBLIC, c -> c.aload(0).invokespecial(parent, "<init>", ConstantDescs.MTD_void).return_());
		});
	}

	static void scan(byte[] bytes, Set<String> have, Deque<String> work, Set<String> members, Set<String> fields) {
		ClassModel cm = CFK.parse(bytes);
		have.add(cm.thisClass().asInternalName());
		for (PoolEntry e : cm.constantPool()) {
			if (e instanceof ClassEntry c) {
				String n = c.asInternalName().replaceFirst("^\\[+L?", "").replace(";", "");
				if (!n.startsWith("java/")) work.push(n);
			} else if (e instanceof FieldRefEntry f) fields.add(f.name().stringValue());
			else if (e instanceof MemberRefEntry m) members.add(m.name().stringValue() + m.type().stringValue());
		}
		// A method that overrides one of Android's may call it through a name of its own class only.
		for (MethodModel m : cm.methods()) members.add(m.methodName().stringValue() + m.methodType().stringValue());
	}

	static String strip(String s) { return s.substring(0, s.length() - 6); }

	static final class Jar implements Closeable {
		final ZipOutputStream z;
		Jar(Path p) throws IOException { Files.createDirectories(p.toAbsolutePath().getParent()); z = new ZipOutputStream(Files.newOutputStream(p)); }
		void add(String name, byte[] b) throws IOException {
			ZipEntry e = new ZipEntry(name + ".class");
			e.setTime(0); // The same input gives the same bytes.
			z.putNextEntry(e); z.write(b); z.closeEntry();
		}
		public void close() throws IOException { z.close(); }
	}
}
