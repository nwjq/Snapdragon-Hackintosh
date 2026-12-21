#!/usr/bin/perl
# SPDX-License-Identifier: MIT
# I01/I03/I06. Sample on the Acer, then compare two snapshots offline.
use strict;
use warnings;
use JSON::PP;
$| = 1;

# Record driver counters with the two battery samples. No polling while
# asleep. Older kernels and saved snapshots may lack all of these.
sub counters {
    my ($line) = @_;
    my %out;
    while ($line =~ /\b(\w+)=(-?\d+|0x[0-9a-f]+)\b/ig) {
        my ($k, $v) = ($1, $2);
        $out{$k} = $v =~ /^0x/i ? hex($v) : 0 + $v;
    }
    return \%out;
}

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
    if ($clock =~ /\b(polls=\d+[^\n]*)/) {
        $record{cpu} = counters($1);
        $record{cpu}{last_irq} = 0 + $1 if $clock =~ /\blast_irq=(\d+)/;
    }
    my $gpu = qx{/usr/sbin/sysctl -n debug.x1e_gpu_slumber_stats 2>/dev/null};
    $record{gpu} = counters($gpu) if $gpu =~ /\bentries=/;
    for my $key (qw(AcerEcSleep AcerAdspStandby AcerEdpSleep AcerTimingGate AcerWakeLight AcerVideoSleep AcerDspSleep AcerAudioSleep)) {
        $record{$key} = counters($1) if $power =~ /"\Q$key\E" = "([^"]*)"/;
    }
    $record{AcerVideoSleep}{skip} = $1 if $power =~ /"AcerVideoSleep" = "[^"]*\bskip=(\w+)/;
    $record{AcerPlatformSleep} = $1 if $power =~ /"AcerPlatformSleep" = "([^"]+)"/;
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
if (defined $b->{cpu} && defined $b->{cpu}{polls}) {
    my $c = $b->{cpu};
    printf "timer_polls=%d polls_per_s=%.2f", $c->{polls}, $c->{polls} / $seconds;
    if (defined $c->{pon_irq}) {
        printf " pon_irq=%d", $c->{pon_irq};
        printf " last_irq=%d", $c->{last_irq} if defined $c->{last_irq} && $c->{last_irq} < 1020;
    }
    for my $k (qw(ret failed groups denied)) {
        printf " %s=%#x", $k, $c->{$k} if defined $c->{$k};
    }
    print "\n";
}
# Firmware residency over the last pair of driver notifications. These
# windows include a little driver work and are independent of battery loss.
if (defined $b->{AcerPlatformSleep}) {
    print "AcerPlatformSleep $b->{AcerPlatformSleep}\n";
}
if (ref $b->{AcerDspSleep} eq 'HASH') {
    for my $name (qw(adsp cdsp)) {
        my ($ms, $idle, $entries) = @{$b->{AcerDspSleep}}{
            "${name}_ms", "${name}_idle_ms", "${name}_entries"};
        next unless $ms && defined $idle && defined $entries && $idle >= 0 && $idle <= $ms;
        printf "%s window_ms=%u idle_ms=%u idle_pct=%.3f entries=%u\n",
            $name, $ms, $idle, 100 * $idle / $ms, $entries;
    }
}
for my $item (qw(gpu AcerEcSleep AcerAdspStandby AcerEdpSleep AcerTimingGate AcerVideoSleep AcerAudioSleep)) {
    next unless ref $b->{$item} eq 'HASH';
    # The first power notification creates some registry properties.
    my $first = $item =~ /^Acer((Video|Audio|Ec)Sleep|AdspStandby)$/ && !defined $a->{$item} && !$a->{count};
    next unless $first || ref $a->{$item} eq 'HASH';
    my @delta;
    for my $key (qw(entries exits wakes fail errors stops starts faults busy late)) {
        my $before = $first ? 0 : $a->{$item}{$key};
        next unless defined $before && defined $b->{$item}{$key};
        push @delta, "$key=" . ($b->{$item}{$key} - $before);
    }
    next unless @delta;
    print "$item delta @delta";
    print " skip=$b->{$item}{skip}" if defined $b->{$item}{skip};
    if ($item eq 'AcerAdspStandby' || $item eq 'AcerEcSleep') {
        for my $key (qw(enterRc exitRc pending)) {
            print " $key=$b->{$item}{$key}" if defined $b->{$item}{$key};
        }
    }
    if ($item eq 'AcerAudioSleep') {
        for my $key (qw(released pending)) {
            printf " %s=%#x", $key, $b->{$item}{$key} if defined $b->{$item}{$key};
        }
    }
    print "\n";
}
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
