#!/usr/bin/perl
# Patch OpenSSL 1.1.1w's configuration files so the bundled Configure /
# Makefile generation works when cross-compiling for Android from a Windows
# host (cmd.exe + Strawberry Perl instead of MSYS2).
#
# 15-android.conf:
#   On Windows, IPC::Cmd::can_run() returns the found executable with
#   backslash separators and 8.3 short names (e.g. TOOLCH~1). The upstream
#   android_ndk() sub only matches forward-slash long paths, so clang is never
#   detected and Configure falls back to a (non-existent) NDK gcc. This patch
#   adds a ndk_which() helper that expands short paths to long paths and
#   normalizes separators before the usual regex checks run.
#
# unix-Makefile.tmpl:
#   The .pl -> .S generator rules are emitted with a 'CC="$(CC)" $(PERL) ...'
#   prefix, which is POSIX shell syntax to set an env var and is invalid in
#   cmd.exe. The ARMv8 perlasm scripts do not read $ENV{CC}, and the compiler
#   is exported through the build env anyway, so on Windows the prefix is
#   simply dropped.
#
#   OPENSSLDIR is computed with File::Spec::Functions catdir(), which joins
#   paths with backslashes on Windows. Those backslashes end up inside the
#   -DOPENSSLDIR="C:\..." C string literal in the Makefile CPPFLAGS and break
#   compilation (\U / \T escape errors). The value is normalized to forward
#   slashes, which C accepts in path string literals.

use strict;
use warnings;

my $file = shift or die "usage: $0 <configurations-dir>\n";
my $android_conf = "$file/15-android.conf";
my $makefile_tmpl = "$file/unix-Makefile.tmpl";

my $done = 0;

if (-f $android_conf) {
    open my $fh, '<', $android_conf or die "open: $!";
    my $content = do { local $/; <$fh> };
    close $fh;
    my $orig = $content;

    my $helper = <<'HELP';
    sub ndk_which {
        my ($name) = @_;
        my $p = which($name);
        return undef unless defined $p;
        if ($^O eq 'MSWin32' && eval { require Win32; 1; }) {
            my $l = Win32::GetLongPathName($p);
            $p = $l if defined $l;
        }
        $p =~ s{\\}{/}g;
        return $p;
    }

HELP
    $content =~ s/(    use File::Spec::Functions;)/$1\n$helper/ or die "helper insert failed";

    $content =~ s/(\$ndk = canonpath\(\$ndk\);)/$1\n            \$ndk =~ s{\\\\}{\/}g;/ or die "\$ndk normalize failed";

    my %repl = (
        'if (which("clang") =~ m|^$ndk/.*/prebuilt/([^/]+)/|) {' =>
        'if (ndk_which("clang") =~ m|^$ndk/.*/prebuilt/([^/]+)/|) {',
        'if (which("llvm-ar") =~ m|^$ndk/.*/prebuilt/([^/]+)/|) {' =>
        'if (ndk_which("llvm-ar") =~ m|^$ndk/.*/prebuilt/([^/]+)/|) {',
        'if (which("$triarch-$cc") !~ m|^$ndk|) {' =>
        'if (ndk_which("$triarch-$cc") !~ m|^$ndk|) {',
        'if (which("$triarch-gcc") !~ m|^$ndk/.*/prebuilt/([^/]+)/|) {' =>
        'if (ndk_which("$triarch-gcc") !~ m|^$ndk/.*/prebuilt/([^/]+)/|) {',
    );
    my $count = 0;
    for my $from (keys %repl) {
        my $n = () = $content =~ s/\Q$from\E/$repl{$from}/g;
        $count += $n;
    }
    die "which() replacements failed (got $count, expected 4)\n" if $count != 4;

    open my $out, '>', $android_conf or die "write: $!";
    print $out $content;
    close $out;
    print "patched 15-android.conf OK (which replacements: $count)\n";
    $done++;
}

if (-f $makefile_tmpl) {
    open my $fh, '<', $makefile_tmpl or die "open: $!";
    my $content = do { local $/; <$fh> };
    close $fh;
    my $orig = $content;

    my $old = '$generator = \'CC="$(CC)" $(PERL)\'.$generator_incs.\' \'.$generator;';
    my $new = '$generator = ($^O eq \'MSWin32\' ? \'$(PERL)\' : \'CC="$(CC)" $(PERL)\').$generator_incs.\' \'.$generator;';
    if (index($content, $old) >= 0) {
        $content =~ s/\Q$old\E/$new/;
    } else {
        die "unix-Makefile.tmpl generator patch failed\n";
    }

    my $old_open = '              $openssldir -}';
    my $new_open = "              \$openssldir =~ s{\\\\}{/}g if \$^O eq 'MSWin32';\n\$openssldir -}";
    if (index($content, $old_open) >= 0) {
        $content =~ s/\Q$old_open\E/$new_open/;
    } else {
        die "unix-Makefile.tmpl OPENSSLDIR patch failed\n";
    }

    open my $out, '>', $makefile_tmpl or die "write: $!";
    print $out $content;
    close $out;
    print "patched unix-Makefile.tmpl OK\n";
    $done++;
}

die "no files patched\n" if $done == 0;
