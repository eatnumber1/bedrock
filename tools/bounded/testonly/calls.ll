; SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
; What clang makes of C++ only sometimes, for //tools/bounded:programs_test, which
; says what the plugin has to find in each function.
target datalayout = "e-p:64:64"
target triple = "x86_64-unknown-linux-gnu"

declare void @elsewhere()
declare void @takes(ptr)
declare void @other(ptr)
declare void @__NoopCoro_ResumeDestroy(ptr)
declare void @"co.cleanup"(ptr)
declare i1 @llvm.type.test(ptr, metadata)

@data = constant i64 0
@table = constant [3 x ptr] [ptr null, ptr @takes, ptr @data],
    !type !10, !type !11, !type !12, !type !13, !type !14
@table_too = constant [3 x ptr] [ptr null, ptr @other, ptr null], !type !11
@unread = external constant [3 x ptr], !type !15
@_ZTVNSt3__114__shared_countE = external constant [3 x ptr], !type !13
@_ZTVNSt3__119__shared_weak_countE = external constant [3 x ptr],
    !type !13, !type !14

define void @Places() !dbg !3 {
  call void @elsewhere(), !dbg !7
  call void @elsewhere(), !dbg !8
  ret void
}

define void @Spins(ptr %p) !dbg !9 {
  br label %loop, !dbg !16
loop:
  %v = load volatile i64, ptr %p, !dbg !17
  %c = icmp eq i64 %v, 0, !dbg !17
  br i1 %c, label %loop, label %out, !dbg !18
out:
  ret void
}

define void @Assembly() {
  call void asm sideeffect "", ""()
  call void asm sideeffect "pause", ""()
  call void asm sideeffect "cpuid", ""()
  ret void
}

define void @Makes(ptr %frame) {
  store ptr @"co.cleanup", ptr %frame
  ret void
}

define void @MakesInAVector(ptr %frame) {
  store <2 x ptr> <ptr @takes, ptr @"co.cleanup">, ptr %frame
  ret void
}

define void @Method(ptr %o) {
  %t = load ptr, ptr %o
  %ok0 = call i1 @llvm.type.test(ptr %t, metadata !"T")
  %slot = getelementptr i8, ptr %t, i64 8
  %f = load ptr, ptr %slot
  call void %f(ptr %o)
  ret void
}

define void @FewerFirst(ptr %o) {
  %t = load ptr, ptr %o
  %ok0 = call i1 @llvm.type.test(ptr %t, metadata !"T")
  %ok1 = call i1 @llvm.type.test(ptr %t, metadata !"Both")
  %slot = getelementptr i8, ptr %t, i64 8
  %f = load ptr, ptr %slot
  call void %f(ptr %o)
  ret void
}

define void @FewerLast(ptr %o) {
  %t = load ptr, ptr %o
  %ok0 = call i1 @llvm.type.test(ptr %t, metadata !"Both")
  %ok1 = call i1 @llvm.type.test(ptr %t, metadata !"T")
  %slot = getelementptr i8, ptr %t, i64 8
  %f = load ptr, ptr %slot
  call void %f(ptr %o)
  ret void
}

define void @OfAFile(ptr %o) {
  %t = load ptr, ptr %o
  %ok0 = call i1 @llvm.type.test(ptr %t, metadata !5)
  %slot = getelementptr i8, ptr %t, i64 8
  %f = load ptr, ptr %slot
  call void %f(ptr %o)
  ret void
}

define void @NoMethod(ptr %o) {
  %t = load ptr, ptr %o
  %ok0 = call i1 @llvm.type.test(ptr %t, metadata !"T")
  %slot = getelementptr i8, ptr %t, i64 0
  %f = load ptr, ptr %slot
  call void %f(ptr %o)
  ret void
}

define void @BehindTheTable(ptr %o) {
  %t = load ptr, ptr %o
  %ok0 = call i1 @llvm.type.test(ptr %t, metadata !"T")
  %slot = getelementptr i8, ptr %t, i64 800
  %f = load ptr, ptr %slot
  call void %f(ptr %o)
  ret void
}

define void @DataForAMethod(ptr %o) {
  %t = load ptr, ptr %o
  %ok0 = call i1 @llvm.type.test(ptr %t, metadata !"T")
  %slot = getelementptr i8, ptr %t, i64 16
  %f = load ptr, ptr %slot
  call void %f(ptr %o)
  ret void
}

define void @UnreadTable(ptr %o) {
  %t = load ptr, ptr %o
  %ok0 = call i1 @llvm.type.test(ptr %t, metadata !"Unread")
  %slot = getelementptr i8, ptr %t, i64 8
  %f = load ptr, ptr %slot
  call void %f(ptr %o)
  ret void
}

define void @TestedLate(ptr %o) {
  %t = load ptr, ptr %o
  %slot = getelementptr i8, ptr %t, i64 8
  %f = load ptr, ptr %slot
  call void %f(ptr %o)
  br label %late
late:
  %ok0 = call i1 @llvm.type.test(ptr %t, metadata !"T")
  ret void
}

define void @OfTheLibrary(ptr %o) {
  %t = load ptr, ptr %o
  %ok0 = call i1 @llvm.type.test(ptr %t, metadata !"_ZTSSt9exception")
  %slot = getelementptr i8, ptr %t, i64 8
  %f = load ptr, ptr %slot
  call void %f(ptr %o)
  ret void
}

define void @OfASharedPointer(ptr %o) {
  %t = load ptr, ptr %o
  %ok0 = call i1 @llvm.type.test(ptr %t, metadata !"_ZTSNSt3__114__shared_countE")
  %slot = getelementptr i8, ptr %t, i64 8
  %f = load ptr, ptr %slot
  call void %f(ptr %o)
  ret void
}

define void @OfAWeakPointer(ptr %o) {
  %t = load ptr, ptr %o
  %ok0 = call i1 @llvm.type.test(ptr %t, metadata !"_ZTSNSt3__119__shared_weak_countE")
  %slot = getelementptr i8, ptr %t, i64 8
  %f = load ptr, ptr %slot
  call void %f(ptr %o)
  ret void
}

define void @EitherResumes(ptr %a, ptr %b, i1 %c, i1 %d) {
  %ra = load ptr, ptr %a
  %rb = load ptr, ptr %b
  %slot = getelementptr i8, ptr %a, i64 8
  %da = load ptr, ptr %slot
  %f = select i1 %c, ptr %ra, ptr %rb
  %h = select i1 %c, ptr %a, ptr %b
  call void %f(ptr %h)
  ret void
}

define void @EitherResumesOne(ptr %a, ptr %b, i1 %c, i1 %d) {
  %ra = load ptr, ptr %a
  %rb = load ptr, ptr %b
  %slot = getelementptr i8, ptr %a, i64 8
  %da = load ptr, ptr %slot
  %f = select i1 %c, ptr %ra, ptr @__NoopCoro_ResumeDestroy
  call void %f(ptr %a)
  ret void
}

define void @FramesChosenApart(ptr %a, ptr %b, i1 %c, i1 %d) {
  %ra = load ptr, ptr %a
  %rb = load ptr, ptr %b
  %slot = getelementptr i8, ptr %a, i64 8
  %da = load ptr, ptr %slot
  %f = select i1 %c, ptr %ra, ptr %rb
  %h = select i1 %d, ptr %a, ptr %b
  call void %f(ptr %h)
  ret void
}

define void @ResumesOrDestroys(ptr %a, ptr %b, i1 %c, i1 %d) {
  %ra = load ptr, ptr %a
  %rb = load ptr, ptr %b
  %slot = getelementptr i8, ptr %a, i64 8
  %da = load ptr, ptr %slot
  %f = select i1 %c, ptr %ra, ptr %da
  call void %f(ptr %a)
  ret void
}

define void @ResumesOrCalls(ptr %a, ptr %b, i1 %c, i1 %d) {
  %ra = load ptr, ptr %a
  %rb = load ptr, ptr %b
  %slot = getelementptr i8, ptr %a, i64 8
  %da = load ptr, ptr %slot
  %f = select i1 %c, ptr %ra, ptr @takes
  call void %f(ptr %a)
  ret void
}

define void @MergedResumes(ptr %a, ptr %b, i1 %c, i1 %d) {
  %ra = load ptr, ptr %a
  %rb = load ptr, ptr %b
  %slot = getelementptr i8, ptr %a, i64 8
  %da = load ptr, ptr %slot
  br i1 %c, label %one, label %two
one:
  br label %both
two:
  br label %both
both:
  %f = phi ptr [ %ra, %one ], [ %rb, %two ]
  %h = phi ptr [ %a, %one ], [ %b, %two ]
  call void %f(ptr %h)
  ret void
}

define void @MergedResumesOne(ptr %a, ptr %b, i1 %c, i1 %d) {
  %ra = load ptr, ptr %a
  %rb = load ptr, ptr %b
  %slot = getelementptr i8, ptr %a, i64 8
  %da = load ptr, ptr %slot
  br i1 %c, label %one, label %two
one:
  br label %both
two:
  br label %both
both:
  %f = phi ptr [ %ra, %one ], [ @__NoopCoro_ResumeDestroy, %two ]
  call void %f(ptr %a)
  ret void
}

define void @MergedDestroys(ptr %a, ptr %b, i1 %c, i1 %d) {
  %ra = load ptr, ptr %a
  %rb = load ptr, ptr %b
  %slot = getelementptr i8, ptr %a, i64 8
  %da = load ptr, ptr %slot
  br i1 %c, label %one, label %two
one:
  br label %both
two:
  br label %both
both:
  %f = phi ptr [ %da, %one ], [ %da, %two ]
  call void %f(ptr %a)
  ret void
}

define void @FramesMergedApart(ptr %a, ptr %b, i1 %c, i1 %d) {
  %ra = load ptr, ptr %a
  %rb = load ptr, ptr %b
  %slot = getelementptr i8, ptr %a, i64 8
  %da = load ptr, ptr %slot
  br i1 %c, label %one, label %two
one:
  br label %both
two:
  br label %both
both:
  %f = phi ptr [ %ra, %one ], [ %rb, %two ]
  br i1 %d, label %three, label %four
three:
  br label %last
four:
  br label %last
last:
  %l = phi ptr [ %a, %three ], [ %b, %four ]
  call void %f(ptr %l)
  ret void
}

define void @AnyFunction(ptr %f, ptr %a) {
  call void %f(ptr %a)
  ret void
}

define void @AnotherWord(ptr %a) {
  %slot = getelementptr i8, ptr %a, i64 16
  %f = load ptr, ptr %slot
  call void %f(ptr %a)
  ret void
}

define void @GivesANumber(ptr %a) {
  %f = load ptr, ptr %a
  %n = call i32 %f(ptr %a)
  ret void
}

!llvm.dbg.cu = !{!0}
!llvm.module.flags = !{!2}
!0 = distinct !DICompileUnit(language: DW_LANG_C_plus_plus, file: !1,
                             emissionKind: LineTablesOnly)
!1 = !DIFile(filename: "unit.cc", directory: "")
!2 = !{i32 2, !"Debug Info Version", i32 3}
!3 = distinct !DISubprogram(name: "Places", file: !1, line: 1, type: !4,
                            unit: !0, spFlags: DISPFlagDefinition)
!4 = !DISubroutineType(types: !5)
!5 = !{}
!6 = distinct !DISubprogram(name: "Inlined", file: !1, line: 4, type: !4,
                            unit: !0, spFlags: DISPFlagDefinition)
!7 = !DILocation(line: 2, scope: !3)
!8 = !DILocation(line: 5, scope: !6, inlinedAt: !7)
!9 = distinct !DISubprogram(name: "Spins", file: !1, line: 6, type: !4,
                            unit: !0, spFlags: DISPFlagDefinition)
!10 = !{i64 0, !"T"}
!11 = !{i64 0, !"Both"}
!12 = !{i64 0, !"_ZTSSt9exception"}
!13 = !{i64 0, !"_ZTSNSt3__114__shared_countE"}
!14 = !{i64 0, !"_ZTSNSt3__119__shared_weak_countE"}
!15 = !{i64 0, !"Unread"}
!16 = !DILocation(line: 7, scope: !9)
!17 = !DILocation(line: 8, scope: !9)
!18 = !DILocation(line: 9, scope: !9)
