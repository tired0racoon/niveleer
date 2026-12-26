#!/usr/bin/perl
# Adds translations from a TSV file (context<TAB>source<TAB>translation, C-style
# \n allowed) to a Qt .ts file: new messages go into their context, which is
# created when missing. Existing messages are left as they are.
# Usage: perl scripts/ts_merge.pl app/i18n/modeler_ru.ts translations.tsv
use strict; use warnings;
my ($ts, $tsv) = @ARGV;
open my $in, '<:encoding(UTF-8)', $ts or die $!; local $/; my $xml = <$in>; close $in;
open my $t, '<:encoding(UTF-8)', $tsv or die $!; my @lines = split /\n/, <$t>; close $t;
sub x { my $s = shift; $s =~ s/\\n/\n/g; $s =~ s/&/&amp;/g; $s =~ s/</&lt;/g; $s =~ s/>/&gt;/g; return $s; }
my $added = 0;
for my $l (@lines) {
    next unless $l =~ /\S/;
    my ($ctx, $src, $tr) = split /\t/, $l, 3;
    die "bad line: $l\n" unless defined $tr;
    my ($s, $r) = (x($src), x($tr));
    my $msg = "    <message><source>$s</source><translation>$r</translation></message>\n";
    if ($xml =~ /<context>\s*<name>\Q$ctx\E<\/name>(.*?)<\/context>/s) {
        next if index($1, "<source>$s</source>") >= 0;
        $xml =~ s/(<context>\s*<name>\Q$ctx\E<\/name>.*?)(<\/context>)/$1$msg$2/s;
    } else {
        $xml =~ s/(<\/TS>)/<context>\n    <name>$ctx<\/name>\n$msg<\/context>\n$1/;
    }
    ++$added;
}
open my $out, '>:encoding(UTF-8)', $ts or die $!; print $out $xml; close $out;
print "added $added\n";
