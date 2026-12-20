#!/usr/bin/perl
# SPDX-License-Identifier: MIT
# I01/I03/I06. Sample on the Acer, then compare two snapshots offline.
use strict;
use warnings;
use JSON::PP;
$| = 1;

sub sample {
    my $start = time;
    my $clock = `/usr/sbin/sysctl -n kern.boottime kern.waketime machdep.x1e_sleep`;
    my ($boot, $wake) = $clock =~ /\bsec = (\d+)/g;
    my %s = $clock =~ /\b(count|aborts|last_ms|total_ms|last_reason|max_s)=([\w()-]+)/g;
    die "missing sleep counters\n" unless defined $wake && keys(%s) == 6;
    my $power = `/usr/sbin/ioreg -rc AppleParavirtDisplay -lw0 -d1`;
    my ($pct, $ac, $chg, $mv, $ma, $cap, $full) = $power =~
        /"X1EBattery" = "up=1 pct=(\d+)% ext=([01]) chg=([01]) mV=(\d+) mA=(-?\d+) cap=(\d+)\/(\d+)\(des=\d+,u=0\)/;
    die "missing battery energy in mWh\n" unless $full && $pct <= 100;
    my $pm = `/usr/bin/pmset -g batt`;
    my ($source, $shown) = $pm =~ /'(AC|Battery) Power'.*?(\d+)%/s;
    die "pmset and battery disagree, sample again after 5 s\n"
        unless defined $shown && $shown == $pct && ($source eq 'AC') == $ac;
    my %record = (%s, time => $start, boot => $boot, wake => $wake, percent => $pct,
                  source => $source, charging => $chg, mV => $mv, mA => $ma,
                  mWh => $cap, full_mWh => $full);
    for (keys %record) {
        $record{$_} += 0 if $record{$_} =~ /^-?\d+$/;
    }
    return \%record;
}

sub read_sample {
    my ($file) = @_;
    open my $fh, '<', $file or die "$file: $!\n";
    my $s = decode_json(do { local $/; <$fh> });
    for (qw(time boot wake count aborts total_ms last_ms percent charging mWh full_mWh)) {
        die "bad field $_\n" unless defined $s->{$_} && $s->{$_} =~ /^\d+$/;
    }
    die "invalid sample\n" unless $s->{full_mWh} && $s->{percent} <= 100 &&
        ($s->{source} // '') =~ /^(AC|Battery)$/ && defined $s->{last_reason};
    return $s;
}

die "usage: $0 [before.json [after.json]]\n" if @ARGV > 2;
my $json = JSON::PP->new->canonical;
unless (@ARGV) {
    print $json->encode(sample()), "\n";
    exit;
}
my $a = read_sample($ARGV[0]);
my $b = @ARGV == 2 ? read_sample($ARGV[1]) : sample();
my $cycles = $b->{count} - $a->{count};
my $aborts = $b->{aborts} - $a->{aborts};
my $seconds = $b->{last_ms} / 1000;
printf "sleep_count_delta=%d aborts_delta=%d last_s=%.3f reason=%s\n",
    $cycles, $aborts, $seconds, $b->{last_reason};
die "need one uninterrupted sleep on the same boot\n" unless
    abs($b->{boot} - $a->{boot}) <= 2 && $cycles == 1 && !$aborts && $seconds > 0 &&
    $b->{total_ms} - $a->{total_ms} == $b->{last_ms} && $b->{wake} > $a->{time} &&
    $b->{wake} <= $b->{time} && $b->{wake} > $a->{wake};
my $awake = $b->{time} - $a->{time} - $seconds;
printf "power=%s->%s percent=%u->%u mWh=%u->%u awake_s=%.1f\n",
    $a->{source}, $b->{source}, $a->{percent}, $b->{percent}, $a->{mWh}, $b->{mWh}, $awake;
die "outside I06: need 6-8 h on battery with both samples near sleep/wake\n" unless
    $seconds >= 6 * 3600 && $seconds <= 8 * 3600 && $awake >= -2 && $awake <= 120 &&
    $a->{source} eq 'Battery' && $b->{source} eq 'Battery' && !$a->{charging} && !$b->{charging};
die "capacity changed or increased, check power history\n" if
    $a->{full_mWh} != $b->{full_mWh} || $a->{mWh} < $b->{mWh} || $a->{percent} < $b->{percent};
my $hours = $seconds / 3600;
printf "drop_points_per_hour=%.2f estimated_mW=%.0f one_percent_mW=%.0f\n",
    ($a->{percent} - $b->{percent}) / $hours, ($a->{mWh} - $b->{mWh}) / $hours,
    $a->{full_mWh} / 100 / $hours;
print "Check pmset sleep/wake history, power source and network separately.\n";
