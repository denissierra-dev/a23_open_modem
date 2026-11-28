package com.a23.volte;

import android.net.LocalServerSocket;
import android.net.LocalSocket;
import android.os.HwBinder;
import android.os.HwBlob;
import android.os.HwParcel;
import android.os.IHwBinder;
import android.os.IHwInterface;
import android.os.RemoteException;
import android.util.Log;

import java.io.DataInputStream;
import java.io.EOFException;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.concurrent.atomic.AtomicInteger;

public final class McpsdBridge {
    private static final String TAG = "McpsdBridge";
    private static final String IFACE_BRIDGE = "vendor.samsung.hardware.radio.bridge@2.0::ISehBridge";
    private static final String IFACE_RESP   = "vendor.samsung.hardware.radio.bridge@2.0::ISehBridgeResponse";
    private static final String IFACE_IND    = "vendor.samsung.hardware.radio.bridge@2.0::ISehBridgeIndication";
    private static final String IFACE_BASE   = "android.hidl.base@1.0::IBase";

    private static final class PendingReq {
        final ClientConn conn;
        final int clientToken;
        PendingReq(ClientConn conn, int clientToken) {
            this.conn = conn;
            this.clientToken = clientToken;
        }
    }

    private static final class ClientConn {
        final LocalSocket sock;
        final OutputStream out;
        volatile boolean closed = false;

        ClientConn(LocalSocket sock) throws IOException {
            this.sock = sock;
            this.out = sock.getOutputStream();
        }

        synchronized void sendFrame(byte[] parcelBytes) throws IOException {
            if (closed) return;
            int len = parcelBytes.length;
            byte[] hdr = new byte[] {
                (byte) ((len >>> 24) & 0xff),
                (byte) ((len >>> 16) & 0xff),
                (byte) ((len >>> 8) & 0xff),
                (byte) (len & 0xff)
            };
            out.write(hdr);
            out.write(parcelBytes);
            out.flush();
        }

        void closeQuietly() {
            closed = true;
            try { sock.close(); } catch ( Throwable ignored ) {}
        }
    }

    private static final class SlotBridge {
        final String sockName;
        final String slotName;
        final AtomicInteger nextSerial = new AtomicInteger(1);
        final ConcurrentHashMap<Integer, PendingReq> pending = new ConcurrentHashMap<>();
        final CopyOnWriteArrayList<ClientConn> clients = new CopyOnWriteArrayList<>();
        volatile IHwBinder bridgeBinder;
        final HwBinder respStub;
        final HwBinder indStub;

        SlotBridge(String sockName, String slotName) {
            this.sockName = sockName;
            this.slotName = slotName;
            this.respStub = new RespStub();
            this.indStub = new IndStub();
        }

        void start() {
            Thread halThread = new Thread(this::maintainHalLoop, "hal-" + slotName);
            halThread.setDaemon(true);
            halThread.start();

            Thread sockThread = new Thread(this::acceptLoop, "sock-" + sockName);
            sockThread.start();
        }

        private void maintainHalLoop() {
            while (true) {
                try {
                    if (bridgeBinder == null) {
                        IHwBinder b = HwBinder.getService(IFACE_BRIDGE, slotName, true);
                        if (b != null) {
                            registerCallbacks(b);
                            b.linkToDeath(cookie -> {
                                Log.w(TAG, slotName + " ISehBridge died, reconnecting...");
                                bridgeBinder = null;
                            }, 0L);
                            bridgeBinder = b;
                            Log.i(TAG, slotName + " bound to ISehBridge -> @" + sockName);
                        }
                    }
                } catch (Throwable t) {
                    Log.e(TAG, slotName + " connect error: " + t);
                    bridgeBinder = null;
                }
                try { Thread.sleep(2000L); } catch (InterruptedException ignored) {}
            }
        }

        private void registerCallbacks(IHwBinder b) throws RemoteException {
            HwParcel req = new HwParcel();
            req.writeInterfaceToken(IFACE_BRIDGE);
            req.writeStrongBinder(respStub);
            req.writeStrongBinder(indStub);
            HwParcel rep = new HwParcel();
            try {
                b.transact(1 /* setResponseFunctions */, req, rep, 0);
                rep.verifySuccess();
                req.releaseTemporaryStorage();
            } finally {
                rep.release();
            }
        }

        void sendToHal(ClientConn conn, int reqId, int clientToken, byte[] payload) {
            IHwBinder b = bridgeBinder;
            if (b == null) {
                Log.w(TAG, slotName + " bridge null, dropping reqId=" + reqId);
                sendSolicited(conn, clientToken, 1 /* RADIO_NOT_AVAILABLE */, null);
                return;
            }
            int serial = nextSerial.getAndIncrement();
            if (serial <= 0) {
                nextSerial.set(1);
                serial = nextSerial.getAndIncrement();
            }
            pending.put(serial, new PendingReq(conn, clientToken));

            ArrayList<Byte> vec = new ArrayList<>(payload.length);
            for (byte v : payload) vec.add(v);

            HwParcel req = new HwParcel();
            req.writeInterfaceToken(IFACE_BRIDGE);
            req.writeInt32(serial);
            req.writeInt8Vector(vec);
            req.writeInt32(reqId);
            HwParcel rep = new HwParcel();
            try {
                b.transact(2 /* sendRequestRaw */, req, rep, 1 /* FLAG_ONEWAY */);
                req.releaseTemporaryStorage();
                Log.i(TAG, slotName + " TX sendRequestRaw serial=" + serial + " token=" + clientToken + " reqId=" + reqId + " len=" + payload.length);
            } catch (Throwable t) {
                Log.e(TAG, slotName + " sendRequestRaw failed: " + t);
                pending.remove(serial);
                bridgeBinder = null;
                sendSolicited(conn, clientToken, 2 /* GENERIC_FAILURE */, null);
            } finally {
                rep.release();
            }
        }

        private void sendSolicited(ClientConn conn, int clientToken, int error, ArrayList<Byte> dataVec) {
            int dataLen = (dataVec != null) ? dataVec.size() : 0;
            int padded = (dataLen + 3) & ~3;
            ByteBuffer bb = ByteBuffer.allocate(16 + padded).order(ByteOrder.LITTLE_ENDIAN);
            bb.putInt(0); // RESPONSE_SOLICITED
            bb.putInt(clientToken);
            bb.putInt(error);
            bb.putInt(dataLen);
            for (int i = 0; i < dataLen; i++) {
                bb.put(dataVec.get(i));
            }
            try {
                conn.sendFrame(bb.array());
            } catch (IOException e) {
                clients.remove(conn);
                conn.closeQuietly();
            }
        }

        private void broadcastUnsolicited(int unsolId, ArrayList<Byte> dataVec) {
            int mappedId = (unsolId >= 50000 && unsolId < 80000) ? (unsolId - 50000) : unsolId;
            int dataLen = (dataVec != null) ? dataVec.size() : 0;
            int padded = (dataLen + 3) & ~3;
            ByteBuffer bb = ByteBuffer.allocate(12 + padded).order(ByteOrder.LITTLE_ENDIAN);
            bb.putInt(1); // RESPONSE_UNSOLICITED
            bb.putInt(mappedId);
            bb.putInt(dataLen);
            for (int i = 0; i < dataLen; i++) {
                bb.put(dataVec.get(i));
            }
            byte[] frame = bb.array();
            Log.i(TAG, slotName + " RX hookRaw unsolId=" + unsolId + "->" + mappedId + " len=" + dataLen + " clients=" + clients.size());
            for (ClientConn c : clients) {
                try {
                    c.sendFrame(frame);
                } catch (IOException e) {
                    clients.remove(c);
                    c.closeQuietly();
                }
            }
        }

        private void acceptLoop() {
            try {
                LocalServerSocket server = new LocalServerSocket(sockName);
                Log.i(TAG, "Listening on abstract socket @" + sockName);
                while (true) {
                    LocalSocket client = server.accept();
                    ClientConn conn = new ClientConn(client);
                    clients.add(conn);
                    Log.i(TAG, "@" + sockName + " client connected (total=" + clients.size() + ")");
                    Thread reader = new Thread(() -> clientReadLoop(conn), "cli-" + sockName);
                    reader.setDaemon(true);
                    reader.start();
                }
            } catch (Throwable t) {
                Log.e(TAG, "acceptLoop @" + sockName + " fatal: " + t);
            }
        }

        private void clientReadLoop(ClientConn conn) {
            try {
                DataInputStream dis = new DataInputStream(conn.sock.getInputStream());
                while (true) {
                    int frameLen = dis.readInt(); // 4-byte big-endian record_stream header
                    if (frameLen <= 0 || frameLen > 65536) {
                        Log.w(TAG, "@" + sockName + " invalid frameLen=" + frameLen);
                        break;
                    }
                    byte[] buf = new byte[frameLen];
                    dis.readFully(buf);
                    if (frameLen < 12) continue;
                    ByteBuffer bb = ByteBuffer.wrap(buf).order(ByteOrder.LITTLE_ENDIAN);
                    int reqId = bb.getInt();
                    int token = bb.getInt();
                    int dataLen = bb.getInt();
                    if (dataLen < 0) dataLen = 0;
                    if (dataLen > buf.length - 12) dataLen = buf.length - 12;
                    byte[] payload = new byte[dataLen];
                    if (dataLen > 0) bb.get(payload, 0, dataLen);
                    sendToHal(conn, reqId, token, payload);
                }
            } catch (EOFException ignored) {
            } catch (Throwable t) {
                Log.w(TAG, "@" + sockName + " client read ended: " + t);
            } finally {
                clients.remove(conn);
                conn.closeQuietly();
                Log.i(TAG, "@" + sockName + " client disconnected (total=" + clients.size() + ")");
            }
        }

        private static boolean handleBaseTransact(String iface, int code, HwParcel request, HwParcel reply, int flags) {
            switch (code) {
                case 0xf43484e: { // interfaceChain
                    request.enforceInterface(IFACE_BASE);
                    reply.writeStatus(0);
                    reply.writeStringVector(new ArrayList<>(Arrays.asList(iface, IFACE_BASE)));
                    reply.send();
                    return true;
                }
                case 0xf444247: { // debug
                    request.enforceInterface(IFACE_BASE);
                    reply.writeStatus(0);
                    reply.send();
                    return true;
                }
                case 0xf445343: { // interfaceDescriptor
                    request.enforceInterface(IFACE_BASE);
                    reply.writeStatus(0);
                    reply.writeString(iface);
                    reply.send();
                    return true;
                }
                case 0xf485348: { // getHashChain
                    request.enforceInterface(IFACE_BASE);
                    reply.writeStatus(0);
                    HwBlob blob = new HwBlob(16);
                    blob.putInt32(8L, 2);
                    blob.putBool(12L, false);
                    HwBlob child = new HwBlob(64);
                    child.putInt8Array(0L, new byte[32]);
                    child.putInt8Array(32L, new byte[32]);
                    blob.putBlob(0L, child);
                    reply.writeBuffer(blob);
                    reply.send();
                    return true;
                }
                case 0xf494e54: // setHALInstrumentation
                case 0xf535953: // notifySyspropsChanged
                    request.enforceInterface(IFACE_BASE);
                    return true;
                case 0xf4c5444: // linkToDeath
                    return true;
                case 0xf504e47: { // ping
                    request.enforceInterface(IFACE_BASE);
                    if ((flags & 1) == 0) {
                        reply.writeStatus(0);
                        reply.send();
                    }
                    return true;
                }
                default:
                    return false;
            }
        }

        private final class RespStub extends HwBinder implements IHwInterface {
            @Override
            public IHwBinder asBinder() { return this; }

            @Override
            public void onTransact(int code, HwParcel request, HwParcel reply, int flags) throws RemoteException {
                if (code == 1) { // sendRequestRawResponse(RadioResponseInfo info, vec<uint8_t> data, int32_t reqId)
                    request.enforceInterface(IFACE_RESP);
                    HwBlob info = request.readBuffer(12L);
                    int type = info.getInt32(0L);
                    int serial = info.getInt32(4L);
                    int error = info.getInt32(8L);
                    ArrayList<Byte> data = request.readInt8Vector();
                    int reqId = request.readInt32();
                    if ((flags & 1) == 0) {
                        reply.writeStatus(0);
                        reply.send();
                    }
                    PendingReq p = pending.remove(serial);
                    Log.i(TAG, slotName + " RX sendRequestRawResponse serial=" + serial + " err=" + error + " reqId=" + reqId + " len=" + (data != null ? data.size() : 0));
                    if (p != null) {
                        sendSolicited(p.conn, p.clientToken, error, data);
                    }
                    return;
                }
                handleBaseTransact(IFACE_RESP, code, request, reply, flags);
            }
        }

        private final class IndStub extends HwBinder implements IHwInterface {
            @Override
            public IHwBinder asBinder() { return this; }

            @Override
            public void onTransact(int code, HwParcel request, HwParcel reply, int flags) throws RemoteException {
                if (code == 1) { // hookRaw(RadioIndicationType type, vec<uint8_t> data, int32_t unsolId)
                    request.enforceInterface(IFACE_IND);
                    int type = request.readInt32();
                    ArrayList<Byte> data = request.readInt8Vector();
                    int unsolId = request.readInt32();
                    if ((flags & 1) == 0) {
                        reply.writeStatus(0);
                        reply.send();
                    }
                    broadcastUnsolicited(unsolId, data);
                    return;
                }
                if (code == 2 || code == 3) { // openFd / execute
                    if ((flags & 1) == 0) {
                        reply.writeStatus(0);
                        reply.send();
                    }
                    return;
                }
                handleBaseTransact(IFACE_IND, code, request, reply, flags);
            }
        }
    }

    public static void main(String[] args) {
        Log.i(TAG, "Starting McpsdBridge ISehBridge<->@Multiclient daemon");
        HwBinder.configureRpcThreadpool(4, false);
        SlotBridge s1 = new SlotBridge("Multiclient", "slot1");
        SlotBridge s2 = new SlotBridge("Multiclient2", "slot2");
        s1.start();
        s2.start();
        HwBinder.joinRpcThreadpool();
    }
}
