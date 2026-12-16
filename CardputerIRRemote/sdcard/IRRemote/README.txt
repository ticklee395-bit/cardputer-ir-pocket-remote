IR POCKET REMOTE — DATABASE

The app reads:
  /IRRemote/remotes.csv

To populate a larger TV/projector library, convert the public Flipper-IRDB
repository using tools/import_flipper_irdb.py (instructions in the project
README). The bundled CSV is only a small smoke-test starter set.

Optional receiver:
  Grove white / GPIO1 <- 3.3 V demodulating IR receiver OUT
  Receiver GND must share Cardputer GND.

The receiver can see incoming IR commands; ordinary TVs/projectors do not
send IR acknowledgements, so power scanning still needs visual confirmation.
