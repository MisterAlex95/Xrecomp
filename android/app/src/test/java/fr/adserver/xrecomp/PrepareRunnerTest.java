package fr.adserver.xrecomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;

import org.junit.Assume;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.rules.Timeout;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.annotation.Config;

import java.io.File;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Map;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.concurrent.TimeUnit;

/** PrepareRunner against scripted fake commands: progress -> done, an error, a hang -> cancel, a kill -> retry. */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class PrepareRunnerTest {
    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();
    @Rule
    public Timeout timeout = new Timeout(60, TimeUnit.SECONDS);

    private final List<PrepareProtocol.Status> seen = new CopyOnWriteArrayList<>();

    private PrepareRunner runner(File script, int jobs, PrepareRunner.Validator v) {
        File cwd = tmp.getRoot();
        PrepareRunner r = new PrepareRunner(new File(tmp.getRoot(), "prepare/12345678"), "12345678", jobs,
                new PrepareRunner.CommandFactory() {
                    @Override
                    public List<String> command(int j) {
                        return TestSupport.sh(script, String.valueOf(j));
                    }

                    @Override
                    public Map<String, String> environment() {
                        return Collections.singletonMap("XBA_TEST_DIR", cwd.getAbsolutePath());
                    }

                    @Override
                    public File workingDir() {
                        return cwd;
                    }
                }, v, seen::add);
        r.statusIntervalMs = 0;
        r.killGraceMs = 500;
        return r;
    }

    private File script(String body) throws Exception {
        File f = tmp.newFile("fake_prepare_" + System.nanoTime() + ".sh");
        TestSupport.write(f, body);
        return f;
    }

    @Test
    public void progressThenDone() throws Exception {
        File s = script("echo 'python: starting'\n"
                        + "echo 'XBA_PROGRESS step=1/5 id=identify pct=100 msg=Halo (4D530004)'\n"
                        + "echo 'XBA_PROGRESS step=2/5 id=analyse pct=50 eta=600 msg=functions: 1200'\n"
                        + "echo 'something on stderr' >&2\n"
                        + "echo 'XBA_PROGRESS step=4/5 id=compile pct=42 eta=300 msg=jobs '$1\n"
                        + "echo 'XBA_PROGRESS step=5/5 id=pack pct=100 msg=libtitle.so'\n"
                        + "echo \"cwd=$(pwd) env=$XBA_TEST_DIR\"\n"
                        + "echo 'XBA_RESULT ok pack=/x/packs/12345678'\n"
                        + "exit 0\n");
        PrepareRunner r = runner(s, 4, () -> null);
        r.begin();
        PrepareProtocol.Status end = r.run();
        assertEquals(PrepareProtocol.DONE, end.state);
        assertEquals("", end.code);
        assertEquals(1, end.attempt);
        PrepareProtocol.Status file = PrepareProtocol.readStatus(r.statusFile());
        assertNotNull(file);
        assertEquals(PrepareProtocol.DONE, file.state);
        assertEquals(100, file.pct);
        assertEquals(r.logFile().getAbsolutePath(), file.log);

        boolean sawCompile = false;
        for (PrepareProtocol.Status st : seen) {
            if ("compile".equals(st.id) && st.pct == 42 && st.eta == 300 && "jobs 4".equals(st.msg))
                sawCompile = true;
        }
        assertTrue("the compile progress reached the listener", sawCompile);

        String log = PrepareProtocol.readText(r.logFile(), 1 << 20);
        assertTrue(log, log.contains("python: starting"));
        assertTrue(log, log.contains("something on stderr"));
        assertTrue(log, log.contains("XBA_PROGRESS step=2/5"));
        assertTrue(log, log.contains("cwd=" + tmp.getRoot().getAbsolutePath() + " env=" + tmp.getRoot()));
        assertFalse(log, log.contains("XBA_PGID"));
    }

    @Test
    public void okButPackInvalid() throws Exception {
        File s = script("echo 'XBA_RESULT ok pack=/x'\nexit 0\n");
        PrepareRunner r = runner(s, 2, () -> PrepareRunner.PACK_INVALID);
        r.begin();
        PrepareProtocol.Status end = r.run();
        assertEquals(PrepareProtocol.FAILED, end.state);
        assertEquals(PrepareRunner.PACK_INVALID, end.code);
    }

    /** The validator's « CODE what » (PrepareService: which Pack.check failed) goes into the message. */
    @Test
    public void okButPackInvalidSaysWhichCheck() throws Exception {
        File s = script("echo 'XBA_RESULT ok pack=/x'\nexit 0\n");
        PrepareRunner r = runner(s, 2, () -> PrepareRunner.PACK_INVALID + " LIB_SIZE");
        r.begin();
        PrepareProtocol.Status end = r.run();
        assertEquals(PrepareRunner.PACK_INVALID, end.code);
        assertEquals("the pack made is not usable (LIB_SIZE)", end.msg);
    }

    /**
     * XRECOMP-12: exit 0, no result line, no pack. Nothing made a pack, so it is not PACK_INVALID: NO_RESULT, with
     * what was seen of the command and the check that failed. With a usable pack it is still done.
     */
    @Test
    public void exitZeroWithoutResult() throws Exception {
        PrepareRunner r = runner(script("echo hello\nexit 0\n"), 2, () -> PrepareRunner.PACK_INVALID + " NO_PACK");
        r.begin();
        PrepareProtocol.Status end = r.run();
        assertEquals(PrepareProtocol.FAILED, end.state);
        assertEquals(PrepareRunner.NO_RESULT, end.code);
        assertTrue(end.msg, end.msg.contains("without a result (1 lines of output, "));
        assertTrue(end.msg, end.msg.contains("no usable pack (NO_PACK)"));
        String log = PrepareProtocol.readText(r.logFile(), 1 << 20);
        assertTrue(log, log.contains("=== no result line: 1 lines of output, "));

        r = runner(script("exit 0\n"), 2, () -> null);
        r.begin();
        end = r.run();
        assertEquals(PrepareProtocol.DONE, end.state);
        assertEquals("", end.msg);
    }

    /**
     * A stand-in for Android 11's setsid (toybox 0.8.3: setpgid(0, 0), so setsid() fails, so vfork): the command
     * goes on in a child, and the parent exits with 0 at once unless -w, then with the child's status.
     */
    private File android11Setsid() throws Exception {
        File f = tmp.newFile("setsid11_" + System.nanoTime());
        TestSupport.write(f, "#!/bin/sh\n"
                             + "if [ \"$1\" = -w ]; then shift; \"$@\"; exit $?; fi\n"
                             + "\"$@\" &\nexit 0\n");
        assertTrue(f.setExecutable(true));
        return f;
    }

    /** XRECOMP-12: under Android 11's setsid the runner waits for the command (-w) and reads its result. */
    @Test
    public void android11SetsidIsWaitedFor() throws Exception {
        String[] paths = PrepareRunner.setsidPaths;
        PrepareRunner.setsidPaths = new String[] { android11Setsid().getAbsolutePath() };
        try {
            File s = script("sleep 1\necho 'XBA_PROGRESS step=1/5 id=identify pct=0 msg=finding default.xbe'\n"
                            + "echo 'XBA_RESULT ok pack=/x'\nexit 0\n");
            PrepareRunner r = runner(s, 2, () -> null);
            r.begin();
            PrepareProtocol.Status end = r.run();
            assertEquals(end.code + " " + end.msg, PrepareProtocol.DONE, end.state);
            String log = PrepareProtocol.readText(r.logFile(), 1 << 20);
            assertTrue(log, log.contains("XBA_PROGRESS step=1/5"));
            assertFalse(log, log.contains("no result line"));

            r = runner(script("echo 'XBA_RESULT error code=CC_FAILED msg=x'\nexit 1\n"), 2, () -> null);
            r.begin();
            assertEquals("the command's own exit status and result", "CC_FAILED", r.run().code);

            List<String> w = PrepareRunner.wrap(Arrays.asList("x"));
            assertEquals(PrepareRunner.setsidPaths[0], w.get(0));
            assertEquals("-w", w.get(1));
        } finally {
            PrepareRunner.setsidPaths = paths;
        }
    }

    /**
     * XRECOMP-12, what a command that leaves its launcher looks like (Android 11's setsid without -w): exit 0 and no
     * output while it still runs. It is ended, and the failure says so (it was « PACK_INVALID »).
     */
    @Test
    public void commandThatLeavesItsLauncher() throws Exception {
        Assume.assumeTrue("setsid", hasSetsid());
        File pid = new File(tmp.getRoot(), "left.pid");
        File s = script("(echo $$ > '" + pid + "'; exec sleep 30) > /dev/null 2>&1 &\n"
                        + "while [ ! -s '" + pid + "' ]; do sleep 0.05; done\nexit 0\n");
        PrepareRunner r = runner(s, 2, () -> PrepareRunner.PACK_INVALID + " NO_PACK");
        r.begin();
        PrepareProtocol.Status end = r.run();
        assertEquals(PrepareProtocol.FAILED, end.state);
        assertEquals(PrepareRunner.NO_RESULT, end.code);
        assertTrue(end.msg, end.msg.contains("0 lines of output, group "));
        assertTrue(end.msg, end.msg.contains(", still running: ended"));
        int left = Integer.parseInt(PrepareProtocol.readText(pid, 64).trim());
        long until = System.currentTimeMillis() + 10000;
        while (new File("/proc/" + left + "/stat").exists() && !zombie(left) && System.currentTimeMillis() < until)
            Thread.sleep(50);
        assertTrue("what it left running is ended", !new File("/proc/" + left).exists() || zombie(left));
    }

    private static boolean zombie(int pid) {
        try {
            String st = PrepareProtocol.readText(new File("/proc/" + pid + "/stat"), 4096);
            return st.substring(st.lastIndexOf(')') + 1).trim().startsWith("Z");
        } catch (java.io.IOException | RuntimeException e) {
            return true;
        }
    }

    @Test
    public void error() throws Exception {
        File s = script("echo 'XBA_PROGRESS step=4/5 id=compile pct=10 msg=x'\n"
                        + "echo 'XBA_RESULT error code=CC_FAILED msg=clang: 3 files failed'\nexit 1\n");
        PrepareRunner r = runner(s, 2, () -> null);
        r.begin();
        PrepareProtocol.Status end = r.run();
        assertEquals(PrepareProtocol.FAILED, end.state);
        assertEquals("CC_FAILED", end.code);
        assertEquals("clang: 3 files failed", end.msg);
        assertEquals("compile", end.id);
        assertEquals(PrepareProtocol.FAILED, PrepareProtocol.readStatus(r.statusFile()).state);
    }

    @Test
    public void exitWithoutResult() throws Exception {
        PrepareRunner r = runner(script("echo garbage\nexit 3\n"), 2, () -> null);
        r.begin();
        assertEquals(PrepareRunner.NO_RESULT, r.run().code);
    }

    @Test
    public void spawnFailure() throws Exception {
        PrepareRunner r = new PrepareRunner(new File(tmp.getRoot(), "p"), "1", 1, new PrepareRunner.CommandFactory() {
            @Override
            public List<String> command(int jobs) {
                return Collections.singletonList("/nonexistent/libxbapython.so");
            }

            @Override
            public Map<String, String> environment() {
                return null;
            }

            @Override
            public File workingDir() {
                return new File("/nonexistent-dir");
            }
        }, null, null);
        r.begin();
        PrepareProtocol.Status end = r.run();
        assertEquals(PrepareProtocol.FAILED, end.state);
        assertTrue(end.code, end.code.equals(PrepareRunner.SPAWN_FAILED) || end.code.equals(PrepareRunner.NO_RESULT));
    }

    /** A hang (a child that also ignores SIGTERM): cancel -> SIGTERM to the group, then SIGKILL; state cancelled. */
    @Test
    public void hangThenCancel() throws Exception {
        File marker = new File(tmp.getRoot(), "child.pid");
        File s = script("echo 'XBA_PROGRESS step=4/5 id=compile pct=5 msg=hanging'\n"
                        + "trap '' TERM\n"
                        + "sh -c 'echo $$ > " + marker.getAbsolutePath() + "; while :; do sleep 1; done' &\n"
                        + "while :; do sleep 1; done\n");
        PrepareRunner r = runner(s, 2, () -> null);
        r.begin();
        PrepareProtocol.Status[] end = new PrepareProtocol.Status[1];
        Thread t = new Thread(() -> end[0] = r.run());
        t.start();
        long until = System.currentTimeMillis() + 10000;
        while (!marker.isFile() && System.currentTimeMillis() < until)
            Thread.sleep(50);
        assertTrue("the fake compiler started", marker.isFile());
        Thread.sleep(200);
        long t0 = System.currentTimeMillis();
        r.cancel();
        t.join(15000);
        assertFalse("the run ended after cancel", t.isAlive());
        assertEquals(PrepareProtocol.CANCELLED, end[0].state);
        assertTrue("SIGKILL came after the grace period", System.currentTimeMillis() - t0 >= 400);
        // The grandchild (a « compiler ») died with the group.
        String pid = PrepareProtocol.readText(marker, 100).trim();
        assertFalse("grandchild " + pid + " still alive", new File("/proc/" + pid).exists()
                                                         && !isZombie(pid));
        assertEquals(PrepareProtocol.CANCELLED, PrepareProtocol.readStatus(r.statusFile()).state);
        String log = PrepareProtocol.readText(r.logFile(), 1 << 20);
        assertTrue(log, log.contains("SIGKILL"));
    }

    private static boolean isZombie(String pid) {
        try {
            String st = PrepareProtocol.readText(new File("/proc/" + pid + "/stat"), 4096);
            return st.substring(st.lastIndexOf(')') + 2).startsWith("Z");
        } catch (Exception e) {
            return true;
        }
    }

    @Test
    public void cancelBeforeStart() throws Exception {
        PrepareRunner r = runner(script("sleep 30\n"), 2, () -> null);
        r.begin();
        r.cancel();
        long t0 = System.currentTimeMillis();
        assertEquals(PrepareProtocol.CANCELLED, r.run().state);
        assertTrue(System.currentTimeMillis() - t0 < 10000);
    }

    /** Killed by a signal once (the phantom-process killer): one retry with half the jobs, then done. */
    @Test
    public void killThenRetryWithHalfTheJobs() throws Exception {
        File jobsLog = new File(tmp.getRoot(), "jobs.txt");
        File once = new File(tmp.getRoot(), "killed-once");
        File s = script("echo $1 >> " + jobsLog.getAbsolutePath() + "\n"
                        + "if [ ! -f " + once.getAbsolutePath() + " ]; then\n"
                        + "  touch " + once.getAbsolutePath() + "\n"
                        + "  echo 'XBA_PROGRESS step=4/5 id=compile pct=30 msg=about to die'\n"
                        + "  kill -9 $$\n"
                        + "fi\n"
                        + "echo 'XBA_PROGRESS step=5/5 id=pack pct=100 msg=ok'\n"
                        + "echo 'XBA_RESULT ok pack=/x'\n");
        PrepareRunner r = runner(s, 6, () -> null);
        r.begin();
        PrepareProtocol.Status end = r.run();
        assertEquals(PrepareProtocol.DONE, end.state);
        assertEquals(2, end.attempt);
        assertEquals(3, end.jobs);
        assertEquals("6\n3\n", PrepareProtocol.readText(jobsLog, 100));
        String log = PrepareProtocol.readText(r.logFile(), 1 << 20);
        assertTrue(log, log.contains("killed by signal 9"));
    }

    @Test
    public void killedTwiceFails() throws Exception {
        File s = script("kill -9 $$\n");
        PrepareRunner r = runner(s, 1, () -> null);
        r.begin();
        PrepareProtocol.Status end = r.run();
        assertEquals(PrepareProtocol.FAILED, end.state);
        assertEquals(PrepareRunner.KILLED, end.code);
        assertEquals(2, end.attempt);
        assertEquals(1, end.jobs);
    }

    /** A process group of its own (PrepareRunner.wrap: setsid), as a Prepare's; its id from the XBA_PGID line. */
    private static final class Group {
        final Process p;
        final int id;

        Group(String script) throws Exception {
            p = new ProcessBuilder(PrepareRunner.wrap(Arrays.asList("/bin/sh", "-c", script)))
                    .redirectErrorStream(true).start();
            String line = new java.io.BufferedReader(new java.io.InputStreamReader(p.getInputStream())).readLine();
            assertNotNull(line);
            assertTrue(line, line.startsWith("XBA_PGID "));
            id = Integer.parseInt(line.substring(9).trim());
        }

        void kill() throws Exception {
            new ProcessBuilder("kill", "-KILL", "--", "-" + id).start().waitFor(3, TimeUnit.SECONDS);
            p.destroyForcibly();
            p.waitFor(3, TimeUnit.SECONDS);
        }
    }

    private static boolean hasSetsid() {
        return PrepareRunner.findBinary("/system/bin/setsid", "/usr/bin/setsid", "/bin/setsid") != null;
    }

    /**
     * killOrphans ends the group named in the pgid file only when it is still that group: its leader's start time
     * and the boot's id match. A number now held by another process (the start time differs), another boot, or an
     * older file with the bare id: left alone, and the file removed all the same.
     */
    @Test
    public void killOrphansOnlyEndsThatGroup() throws Exception {
        Assume.assumeTrue("setsid", hasSetsid());
        PrepareRunner r = runner(script("true\n"), 1, () -> null);
        File f = r.pgidFile();
        assertTrue(f.getParentFile().mkdirs() || f.getParentFile().isDirectory());
        Group g = new Group("sleep 30");
        try {
            long start = PrepareRunner.startTime(g.id);
            assertTrue("start time read from /proc", start > 0);
            String boot = PrepareRunner.bootId();
            for (String stale : new String[] {String.valueOf(g.id), g.id + " " + (start + 1) + " " + boot,
                                              g.id + " " + start + " another-boot"}) {
                TestSupport.write(f, stale);
                r.killOrphans();
                assertFalse("the file is removed: " + stale, f.exists());
                assertFalse("not killed for a stale file: " + stale, g.p.waitFor(300, TimeUnit.MILLISECONDS));
            }
            TestSupport.write(f, (g.id + " " + start + " " + boot).trim());
            r.killOrphans();
            assertFalse(f.exists());
            assertTrue("that group is ended", g.p.waitFor(10, TimeUnit.SECONDS));
        } finally {
            g.kill();
        }
    }

    /** A group whose leader has exited is still that group while a child is in it; not once it is empty. */
    @Test
    public void groupOutlivesItsLeader() throws Exception {
        Assume.assumeTrue("setsid", hasSetsid());
        Group g = new Group("sleep 30 & sleep 1");
        try {
            long start = PrepareRunner.startTime(g.id);
            assertTrue(start > 0);
            assertTrue(PrepareRunner.groupIsThatOne(g.id, start));
            assertFalse("another start time", PrepareRunner.groupIsThatOne(g.id, start + 1));
            assertTrue(g.p.waitFor(10, TimeUnit.SECONDS));
            assertFalse("the leader is gone", new File("/proc/" + g.id).exists());
            assertTrue("its child still holds the group", PrepareRunner.groupIsThatOne(g.id, start));
            g.kill();
            long until = System.currentTimeMillis() + 10000;
            while (PrepareRunner.groupIsThatOne(g.id, start) && System.currentTimeMillis() < until)
                Thread.sleep(50);
            assertFalse("an empty group", PrepareRunner.groupIsThatOne(g.id, start));
        } finally {
            g.kill();
        }
    }

    @Test
    public void signalDecoding() {
        assertEquals(9, PrepareRunner.signalOf(137));
        assertEquals(9, PrepareRunner.signalOf(9));
        assertEquals(15, PrepareRunner.signalOf(143));
        assertEquals(11, PrepareRunner.signalOf(139));
        assertEquals(0, PrepareRunner.signalOf(1));
        assertEquals(0, PrepareRunner.signalOf(0));
        assertEquals(0, PrepareRunner.signalOf(130));
        assertEquals(0, PrepareRunner.signalOf(6));
    }
}
