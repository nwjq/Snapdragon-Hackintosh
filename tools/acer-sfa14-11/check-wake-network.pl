#!/usr/bin/perl
# I07. Start on the Acer before sleep. No root access or power changes.
use strict;
use warnings;
use Time::HiRes qw(time sleep);
$| = 1;

sub wake {
    my ($s, $u) = `/usr/sbin/sysctl -n kern.waketime` =~ /sec = (\d+), usec = (\d+)/;
    die "no wake timestamp\n" unless defined $s;
    return $s + $u / 1e6;
}

sub routed {
    return `/sbin/route -n get default 2>/dev/null` =~ /interface: en0\b/ ? 1 : 0;
}

my ($gateway) = `/usr/sbin/ipconfig getoption en0 router` =~ /(\d+\.\d+\.\d+\.\d+)/;
die "need a default route and IPv4 gateway on en0\n" unless $gateway && routed();
my $before = wake();
my $start = time;
print "armed\n";
my $t;
while (1) {
    $t = wake();
    last if $t != $before;
    die "wake timeout\n" if time - $start > 115;
    sleep 0.15;
}
sub note { printf "%07.3f %s\n", time - $t, $_[0] }
note('running');

# Probe independently. Waiting for the first ping would bias the HTTPS time.
my $ping = fork() // die "fork: $!";
if (!$ping) {
    while (time - $t < 42) {
        if (!system("/sbin/ping -n -c 1 -t 1 -W 350 $gateway >/dev/null 2>&1")) {
            note('router OK');
            exit 0;
        }
        sleep 0.1;
    }
    note('router timeout');
    exit 1;
}

my $http = fork() // die "fork: $!";
if (!$http) {
    my $count = 0;
    while (time - $t < 42) {
        my $begin = time - $t;
        my $out = `/usr/bin/curl -q --noproxy '*' -4 -s --connect-timeout 1.2 --max-time 4 -o /dev/null -w '%{http_code} lookup=%{time_namelookup} connect=%{time_connect} tls=%{time_appconnect} first=%{time_starttransfer} bytes=%{size_download}' https://www.apple.com.cn/`;
        my $rc = $? >> 8;
        note(sprintf("request=%d start=%.3f rc=%d %s", ++$count, $begin, $rc, $out));
        exit 0 if !$rc && $out =~ /^200 / && routed();
        sleep 0.3;
    }
    note('HTTPS timeout');
    exit 1;
}

# Sample past the first HTTP response. Station status can lag real traffic.
my $last = '';
while (time - $t < 32) {
    my ($line) = `/usr/sbin/sysctl -b debug.x1e_wifi_stats` =~ /station: (stage=\d+ state=\d+ freq=\d+)/;
    my $ip = length(`/usr/sbin/ipconfig getifaddr en0 2>/dev/null`) ? 1 : 0;
    my $msg = ($line // 'no station') . " address=$ip route=" . routed();
    note($msg) if $last ne $msg;
    $last = $msg;
    sleep 0.15;
}
waitpid($ping, 0);
waitpid($http, 0);
my $success = $? == 0;
note($success ? 'done' : 'failed');
exit($success ? 0 : 1);
