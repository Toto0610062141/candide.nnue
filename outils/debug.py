#!/usr/bin/env python3
"""Debug : rejoue les premiers demi-coups en journalisant les échanges UCI."""
import chess
import subprocess
import sys
import threading
import queue
import time

class Engine:
    def __init__(self, path, nom):
        self.nom = nom
        self.p = subprocess.Popen([path], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, text=True, bufsize=1)
        self.q = queue.Queue()
        threading.Thread(target=self._lire, daemon=True).start()

    def _lire(self):
        for ligne in self.p.stdout:
            self.q.put(ligne.rstrip("\n"))
        self.q.put(None)

    def envoyer(self, s):
        print("  [%s] >> %s" % (self.nom, s))
        self.p.stdin.write(s + "\n")
        self.p.stdin.flush()

    def lire_jusqua(self, prefixe, delai=15):
        fin = time.monotonic() + delai
        while time.monotonic() < fin:
            try:
                ligne = self.q.get(timeout=max(0.05, fin - time.monotonic()))
            except queue.Empty:
                print("  [%s] << (timeout)" % self.nom)
                return None
            if ligne is None:
                return None
            print("  [%s] << %s" % (self.nom, ligne))
            if ligne.startswith(prefixe):
                return ligne
        return None

def main():
    blanc = Engine("./candide-nnue.exe", "NNUE")
    noir = Engine("./adversaires/candide-1.0.exe", "CANDIDE")
    for e in (blanc, noir):
        e.envoyer("uci")
        e.lire_jusqua("uciok")
        e.envoyer("isready")
        e.lire_jusqua("readyok")
    board = chess.Board()
    for ply in range(4):
        moteur = blanc if board.turn == chess.WHITE else noir
        fen = board.fen()
        print("ply %d, trait %s, fen=%s" % (ply + 1, "blancs" if board.turn else "noirs", fen))
        moteur.envoyer("position fen " + fen)
        moteur.envoyer("go movetime 200")
        ligne = moteur.lire_jusqua("bestmove")
        if ligne is None:
            print("PAS DE BESTMOVE")
            return 1
        bm = ligne.split()[1]
        m = chess.Move.from_uci(bm)
        print("  -> coup retenu: %s (legal: %s)" % (bm, m in board.legal_moves))
        board.push(m)
    for e in (blanc, noir):
        e.envoyer("quit")
    return 0

sys.exit(main())
