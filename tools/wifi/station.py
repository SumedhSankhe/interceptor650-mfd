"""Run the isolated station qualification on the Windows development machine."""
import argparse
import secrets
import time
from bench_host import Board, hotspot, interface_ip, temporary_firewall
from endpoint import Endpoint


from protocol import batch


def join(board):
    for attempt in range(3):
        try:
            board.cmd("join")
            return
        except RuntimeError:
            if attempt == 2:
                raise
            time.sleep(1)
            board.cmd("scan")


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    parser.add_argument("output")
    parser.add_argument("--smoke",action="store_true")
    parser.add_argument("--firewall", action="store_true")
    parser.add_argument("--section",choices=["all","connected","faults"],default="all")
    args=parser.parse_args()
    board=Board(args.port,args.output)
    owned=False
    endpoint=None
    ssid="MFD-"+secrets.token_hex(6)
    key=secrets.token_hex(16)
    try:
        board.cmd("ping")
        hotspot("start",ssid,key)
        owned=True
        addr=interface_ip()
        if args.firewall:
            temporary_firewall(addr)
        endpoint=Endpoint(addr)
        endpoint.start()
        if args.section != "connected":
            board.phase="disabled"
            if not args.smoke and args.section == "all":
                time.sleep(68)
            board.phase="bad_auth"
            board.cmd("sta "+ssid+" "+secrets.token_hex(16))
            board.cmd("scan")
            board.cmd("join",success=False)
            board.cmd("off")
            board.phase="initialized"
        board.cmd("sta "+ssid+" "+key)
        if not args.smoke and args.section == "all":
            time.sleep(68)
        board.phase="scanning"
        board.cmd("scan")
        if not args.smoke and args.section == "all":
            until=time.monotonic()+68
            while time.monotonic()<until:
                board.cmd("scan")
        board.phase="cycles"
        for _ in range(0 if args.section == "connected" else 1 if args.smoke else 10):
            join(board)
            board.cmd("leave")
        join(board)
        board.phase="idle"
        if not args.smoke and args.section in ("all", "faults"):
            time.sleep(68)
        board.phase="transport"
        for kind in "TUH":
            batch(board,kind,64,1)
        if args.smoke:
            print("station smoke passed",flush=True)
            return
        if args.section != "faults":
            board.phase="endurance"
            begin=time.monotonic()
            for i in range(625):
                kind,size=(("T",64),("U",96),("H",256),("T",4096))[i%4]
                batch(board,kind,size,1)
                time.sleep(max(0,begin+i+1-time.monotonic()))
            board.phase="stress"
            end=time.monotonic()+68
            while time.monotonic()<end:
                for kind,size in (("U",256),("U",1200),("T",1024),("T",8192),("T",32768),("H",16384)):
                    batch(board,kind,size,12)
            if args.section == "connected":
                if endpoint.bad or endpoint.reordered:
                    raise ValueError("host integrity or sequence failure")
                return
        board.phase="faults"
        endpoint.cut_tcp=True
        batch(board,"T",128,1,False)
        endpoint.cut_tcp=False
        endpoint.drop_udp=True
        batch(board,"U",128,2,False)
        endpoint.drop_udp=False
        endpoint.close()
        batch(board,"T",128,1,False)
        hotspot("stop")
        owned=False
        for _ in range(25):
            if "link=0 ip=0" in board.cmd("status"):
                break
            time.sleep(1)
        else:
            raise RuntimeError("AP loss did not clear link")
        hotspot("start",ssid,key)
        owned=True
        endpoint=Endpoint(interface_ip())
        endpoint.start()
        board.phase="recovery"
        board.cmd("scan")
        join(board)
        batch(board,"T",128,1)
        board.cmd("leave")
        # Fresh netif lease state after stopping the DHCP client; a bounded join
        # must fail without an address before DHCP is restarted.
        board.phase="dhcp_fault"
        board.cmd("nodhcp")
        board.cmd("join",success=False)
        board.cmd("dhcp")
        board.cmd("off")
        board.phase="reinit"
        board.cmd("sta "+ssid+" "+key)
        board.cmd("scan")
        join(board)
        if endpoint.bad or endpoint.reordered:
            raise ValueError("payload or sequence error on Windows endpoint")
        print("station qualification completed",flush=True)
    finally:
        try:
            if endpoint:
                endpoint.close()
            board.phase="shutdown"
            board.cmd("off",timeout=4)
        finally:
            try:
                if owned:
                    hotspot("stop")
            finally:
                board.close()


if __name__=="__main__":
    main()
