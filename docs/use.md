python3 tools/itch_to_mold.py sample/20190730.BX_ITCH_50.gz sample/SPY.mold --symbol SPY

./cmake-build-debug/Orderbook-cpp sample/SPY.mold sample/SPY.snapshot.bin --symbol SPY 
    --trace sample/SPY.trace.txt --state sample/SPY.state.txt

python3 tools/show_book.py book sample/SPY.trace.txt --at 5000

python3 tools/show_book.py snapshot sample/SPY.snapshot.bin --changes