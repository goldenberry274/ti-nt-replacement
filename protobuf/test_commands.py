import commands_pb2 as pb

request = pb.Request()
request.request_id = 1
request.wlan_sta_role_up.regulatory_domain = "EU"

# Serialize
encoded = request.SerializeToString()
print("Encoded:", encoded.hex(" "))

# Deserialize
decoded = pb.Request()
decoded.ParseFromString(encoded)

assert decoded == request

print("Decoded:", decoded)
print("Test passed!")