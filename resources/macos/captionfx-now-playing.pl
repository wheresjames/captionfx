#!/usr/bin/perl
# Runs mediaremote-adapter.pl (next to this file) for CaptionFX, and ends it when CaptionFX
# goes away, however it goes (quit, crash, kill): a watcher process reads standard input,
# a pipe only CaptionFX holds the other end of, and at its end sends the adapter SIGTERM,
# which stops its stream cleanly. Its own output is otherwise only written when the song
# changes, so a broken pipe alone could leave it running for hours.
#
# Run by /usr/bin/perl (an Apple binary: the one MediaRemote still answers) as
#   captionfx-now-playing.pl FRAMEWORK_PATH stream [OPTIONS...]
# with the adapter's own arguments.

use strict;
use warnings;
use File::Basename ();
use File::Spec ();
use POSIX ();

my $adapter_pid = $$;
my $watcher = fork();
die "captionfx-now-playing: fork: $!\n" unless defined $watcher;
if ($watcher == 0) {
  close STDOUT;  # so CaptionFX sees the adapter's end of output when the adapter exits
  my $buf;
  1 while sysread(STDIN, $buf, 4096);
  kill 'TERM', $adapter_pid;
  POSIX::_exit(0);
}
close STDIN;

my $adapter = File::Spec->catfile(File::Basename::dirname(File::Spec->rel2abs(__FILE__)),
                                  'mediaremote-adapter.pl');
-r $adapter or die "captionfx-now-playing: $adapter: $!\n";
# The adapter's script ends with exit on failure; on success its stream returns here.
do $adapter;
my $error = $@;
kill 'TERM', $watcher;
die "captionfx-now-playing: $adapter: $error\n" if $error;
