#!/usr/bin/perl
# Lists translatable strings of app/src that the .ts file does not have yet.
# Usage: perl scripts/ts_missing.pl app/i18n/modeler_ru.ts app/src/*.cpp
# Output: one "context<TAB>source" per line (C escapes kept, e.g. \n).
use strict; use warnings;
my ($ts, @files) = @ARGV;
my %have;
open my $t, '<:encoding(UTF-8)', $ts or die $!;
my $ctx = '';
local $/; my $xml = <$t>;
while ($xml =~ /<context>\s*<name>([^<]*)<\/name>(.*?)<\/context>/sg) {
    my ($c, $body) = ($1, $2);
    while ($body =~ /<source>(.*?)<\/source>/sg) { $have{"$c\t" . unxml($1)} = 1; }
}
sub unxml { my $s = shift; $s =~ s/&lt;/</g; $s =~ s/&gt;/>/g; $s =~ s/&quot;/"/g; $s =~ s/&apos;/'/g; $s =~ s/&amp;/&/g; return $s; }
sub unc { my $s = shift; $s =~ s/\\n/\n/g; $s =~ s/\\"/"/g; $s =~ s/\\\\/\\/g; return $s; }
my $lit = qr/"(?:[^"\\]|\\.)*"(?:\s*"(?:[^"\\]|\\.)*")*/s;
sub joinlit { my $s = shift; my $r = ''; while ($s =~ /"((?:[^"\\]|\\.)*)"/g) { $r .= $1; } return unc($r); }
my %classOf = (main_window => 'MainWindow', main_window_sketch => 'MainWindow', smoke_test => 'MainWindow',
               command_panel => 'CommandPanel', sketch_panel => 'SketchPanel', sketch_editor => 'SketchEditor',
               parameters_dialog => 'ParametersDialog', demo_teapot => 'MainWindow', demo_teapot2 => q(MainWindow), main_window_handles => q(MainWindow), main_window_selection => q(MainWindow), viewport => q(Viewport), viewport_sketch => q(Viewport), render_dialog => q(RenderDialog), plugin_dialog => q(PluginDialog), demo_teapot3 => q(MainWindow), main_window_project => q(MainWindow), project_panel => q(ProjectPanel), render_panel => q(RenderPanel), settings_dialog => q(SettingsDialog), main_window_ui => q(MainWindow), command_layout => q(MainWindow));
my %seen;
for my $f (@files) {
    open my $h, '<:encoding(UTF-8)', $f or next; my $src = <$h>;
    (my $base = $f) =~ s/.*[\/\\]//; $base =~ s/\.cpp$//;
    my $cls = $classOf{$base} ? "modeler::app::$classOf{$base}" : undef;
    while ($src =~ /(?<![A-Za-z_:])(?:tr|QT_TR_NOOP)\(\s*($lit)/g) {
        next unless $cls; my $k = "$cls\t" . joinlit($1);
        print_missing($k);
    }
    while ($src =~ /(?:QT_TRANSLATE_NOOP|QCoreApplication::translate)\(\s*"([^"]+)"\s*,\s*($lit)/g) {
        print_missing("$1\t" . joinlit($2));
    }
}
sub print_missing { my $k = shift; return if $have{$k} || $seen{$k}++; (my $o = $k) =~ s/\n/\\n/g; binmode STDOUT, ':encoding(UTF-8)'; print "$o\n"; }
