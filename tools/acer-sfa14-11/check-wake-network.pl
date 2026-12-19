#!/usr/bin/perl
# I07. Start on the Acer before sleep. No root access or power changes.
use strict;
use warnings;
use POSIX qw(WNOHANG);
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

# Station counters are cached. Capture macOS link and resolver changes
# independently, without logging addresses, domain names or the SSID.
sub network {
    my $interface = `/sbin/ifconfig en0 2>/dev/null`;
    my ($link) = $interface =~ /\bstatus:\s+(\w+)/;
    $link //= 'unknown';
    my $ip = length(`/usr/sbin/ipconfig getifaddr en0 2>/dev/null`) ? 1 : 0;
    my $route = routed();
    my $dns = `/usr/sbin/scutil --dns 2>/dev/null`;
    my $servers = 'unknown';
    if ($? == 0) {
        my ($primary) = $dns =~ /^resolver #1\s*\n(.*?)(?=^resolver #|^DNS configuration|\z)/ms;
        $servers = () = ($primary // '') =~ /^\s*nameserver\[\d+\]/mg;
    }
    return "address=$ip route=$route link=$link dns=$servers";
}

# Keep the same record format with or without the optional AWDL driver.
# Do not log the raw counters, which include peer identifiers.
sub awdl {
    my $stats = `/usr/sbin/sysctl -n debug.x1e_wifi_awdl_stats 2>/dev/null`;
    my ($sync) = $stats =~ /^started=.*?\bsync=(\d+)/m;
    my ($active, $peers) = $stats =~ /^hwdp: .*?\bactive=(\d+).*?\bpeers=(\d+)/m;
    return 'awdl=unknown' unless defined($sync) && defined($peers);
    return "awdl=$sync active=$active peers=$peers";
}

# An address may survive while the radio is still scanning. Include the
# driver scan counter and last error without logging the network identity.
sub station {
    my ($line) = `/usr/sbin/sysctl -b debug.x1e_wifi_stats` =~ /^station: (.*)$/m;
    return 'no station' unless defined $line && $line =~ /^(stage=\d+ state=\d+ freq=\d+)\b/;
    my $state = $1;
    $state .= " $1" if $line =~ /\b(scans=\d+)\b/;
    $state .= " $1" if $line =~ /\b(err=-?\d+)\b/;
    return $state;
}

my ($gateway) = `/usr/sbin/ipconfig getoption en0 router` =~ /(\d+\.\d+\.\d+\.\d+)/;
die "need a default route and IPv4 gateway on en0\n" unless $gateway && routed();
my $before = wake();
my $start = time;
print "armed\n", "before ", station(), " ", awdl(), "\n";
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
# After a 94 s sleep the first new association took ~97 s. Keep probing
# until a request succeeds or the two-minute observation window ends.
my $deadline = $t + 120;
my $ping = fork() // die "fork: $!";
if (!$ping) {
    while (time < $deadline) {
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
    while (time < $deadline) {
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
my $success;
while (time - $t < 32 || !defined $success) {
    if (!defined $success) {
        my $pid = waitpid($http, WNOHANG);
        die "waitpid: $!" if $pid < 0 && !$!{EINTR};
        $success = $? == 0 if $pid == $http;
    }
    my $line = station();
    my $msg = "$line " . network() . " " . awdl();
    note($msg) if $last ne $msg;
    $last = $msg;
    # A short re-association can remove the resolver for less than 150 ms.
    sleep(time - $t < 3 ? 0.04 : 0.15);
}
waitpid($ping, 0);
note($success ? 'done' : 'failed');
exit($success ? 0 : 1);
