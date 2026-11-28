-- ===========================================================
-- Title		:	usp_LoadRetryReadySingleDelivery
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2012-06-15
-- Description	:	Àç¹è¼ÛÇÒ ¹è¼Û Á¤º¸¸¦ Á¶È¸
-- ===========================================================
CREATE PROCEDURE dbo.usp_LoadRetryReadySingleDelivery
(
	@DeliveryID		BIGINT
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1;

	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		-- Parameter validity check
		IF	(	ISNULL(@DeliveryID, -1) <= 0	)
			RAISERROR(N'invalid parameter, deliveryId:0x%I64X', 16, @ERR_FAILURE, @DeliveryID);
		
		BEGIN
			SELECT	Delivery.DeliveryID,
					Delivery.DeliveryReason,
					Delivery.SaleID,
					Delivery.PawnID,
					Delivery.PawnOwnerServiceID,
					Delivery.PawnOwnerWID,
					Delivery.PawnOwnerPCID,
					Delivery.PawnOwnerName,
					Delivery.RecipientWID,
					Delivery.RecipientPCID,
					Delivery.RecipientName,
					Delivery.MarketStatementTitle,
					Delivery.MarketStatementBody,
					Delivery.JobStatus,
					Delivery.MoneyAmount,
					Item.CommonCategory,
					Item.FirstCategory,
					Item.SecondCategory,
					Item.ThirdCategory,
					Item.ItemType,
					Item.InstanceID,
					Item.DataID,
					Item.[Level],
					Item.[Exp],
					Item.Amount,
					Item.Grade,
					Item.EquipLevel,
					Item.ItemXmlData
			FROM	(
						SELECT	DeliveryID,
								DeliveryReason,
								SaleID,
								PawnID,
								PawnOwnerServiceID,
								PawnOwnerWID,
								PawnOwnerPCID,
								PawnOwnerName,
								RecipientWID,
								RecipientPCID,
								RecipientName,
								MarketStatementTitle,
								MarketStatementBody,
								ItemID,
								MoneyAmount,
								JobStatus
						FROM	dbo.Delivery
						WHERE	DeliveryID	= @DeliveryID
						AND		JobStatus	= 2	-- Àç¹è¼Û ÁØºñ
					)	Delivery
					LEFT OUTER LOOP JOIN
					(
						SELECT	SaleID,
								CommonCategory,
								FirstCategory,
								SecondCategory,
								ThirdCategory,
								ItemType,
								InstanceID,
								DataID,
								[Level],
								[Exp],
								Amount,
								Grade,
								EquipLevel,
								CAST(ItemXmlData AS NVARCHAR(1024))	ItemXmlData
						FROM	dbo.SaleItem
					)	Item
					ON	Item.SaleID	= Delivery.ItemID;
		END
		
		RETURN	@ERR_SUCCESS;
	END TRY
	BEGIN CATCH
		IF	(XACT_STATE() != 0 AND @INIT_TRANCOUNT = 0)	BEGIN
			ROLLBACK;
			EXEC dbo.usp_LogError;
		END
		
		DECLARE	@ERR_NUMBER		INT				= ERROR_NUMBER(),
				@ERR_SEVERITY	INT				= ERROR_SEVERITY(),
				@ERR_STATE		INT				= ERROR_STATE(),
				@ERR_PROCEDURE	NVARCHAR(126)	= ERROR_PROCEDURE(),
				@ERR_MESSAGE	NVARCHAR(2048)	= ERROR_MESSAGE(),
				@ERR_CODE		INT				= @ERR_FAILURE;
		
		IF	(@ERR_NUMBER >= 50000)	BEGIN
			IF	(@ERR_PROCEDURE = OBJECT_NAME(@@PROCID))
				SET	@ERR_CODE = @ERR_STATE;
		END
		
		IF	(@@NESTLEVEL = 1)
			RAISERROR(N'[%s], %s', @ERR_SEVERITY, @ERR_CODE, @ERR_PROCEDURE, @ERR_MESSAGE);
		ELSE
			RAISERROR(@ERR_MESSAGE, @ERR_SEVERITY, @ERR_CODE);
		
		RETURN	@ERR_CODE;
	END CATCH
END
